#include <doctest/doctest.h>

#include <chrono>
#include <stdexcept>

#include "mmsim/backtest/backtest.hpp"
#include "mmsim/sim/order_flow.hpp"
#include "mmsim/sim/sim_venue.hpp"

using namespace mmsim;
using namespace std::chrono_literals;

namespace {

const Symbol kOpt = "SPY261218C00600000";
const Timestamp kT0{std::chrono::sys_days{std::chrono::year{2026} / 12 / 14} + 14h + 30min};

struct Market {
    ManualClock clock{kT0};
    SimVenue venue{clock};
    Market() { venue.list_symbol(kOpt); }
};

OrderFlowConfig all_informed() {
    OrderFlowConfig c;
    c.symbol = kOpt;
    c.aggressive_share = 1.0;  // every new order crosses...
    c.informed_share = 1.0;    // ...and every one comes from an informed trader
    c.cancel_share = 0.0;
    return c;
}

}  // namespace

TEST_CASE("informed traders buy when the fair value is about to rise") {
    Market m;
    ConstantFairValue now{500};
    ConstantFairValue later{520};  // they know it will be 520 in 10 s
    // Someone offers 1000 at 505: a sure profit for whoever knows the future.
    REQUIRE(m.venue.submit_external({1'000'000, kOpt, Side::Sell, 505, 1000}));

    OrderFlowGenerator flow{all_informed(), m.venue, now, kT0, &later};
    flow.run_until(m.clock, kT0 + 10s);
    CHECK(flow.stats().informed > 0);
    CHECK(flow.stats().informed == flow.stats().aggressive);
    CHECK(flow.stats().executions > 0);
    // They only bought: the offer at 505 shrank, and nothing rests on the bid side.
    CHECK(m.venue.book(kOpt)->depth_at(Side::Sell, 505) < 1000);
    CHECK_FALSE(m.venue.book(kOpt)->best_bid().has_value());
}

TEST_CASE("informed traders sell when the fair value is about to fall, never below it") {
    Market m;
    ConstantFairValue now{500};
    ConstantFairValue later{490};
    REQUIRE(m.venue.submit_external({1'000'000, kOpt, Side::Buy, 495, 1000}));  // a bid above 490
    REQUIRE(m.venue.submit_external({1'000'001, kOpt, Side::Buy, 485, 1000}));  // a bid below 490

    OrderFlowGenerator flow{all_informed(), m.venue, now, kT0, &later};
    flow.run_until(m.clock, kT0 + 10s);
    CHECK(flow.stats().informed > 0);
    CHECK(m.venue.book(kOpt)->depth_at(Side::Buy, 495) < 1000);
    CHECK(m.venue.book(kOpt)->depth_at(Side::Buy, 485) == 1000);  // below the future value: untouched
}

TEST_CASE("when the future equals the present, informed traders act like everyone else") {
    Market m;
    ConstantFairValue now{500};
    ConstantFairValue later{500};
    OrderFlowConfig c = all_informed();
    c.aggressive_share = 0.5;
    OrderFlowGenerator flow{c, m.venue, now, kT0, &later};
    flow.run_until(m.clock, kT0 + 60s);
    CHECK(flow.stats().informed == 0);
    CHECK(flow.stats().passive + flow.stats().aggressive > 0);
}

TEST_CASE("without a lookahead model nobody is informed, and the flow is unchanged") {
    Market a, b;
    ConstantFairValue fair{500};
    OrderFlowConfig plain;
    plain.symbol = kOpt;
    OrderFlowConfig with_share = plain;
    with_share.informed_share = 0.5;  // no lookahead given: no effect

    OrderFlowGenerator fa{plain, a.venue, fair, kT0};
    OrderFlowGenerator fb{with_share, b.venue, fair, kT0};
    fa.run_until(a.clock, kT0 + 600s);
    fb.run_until(b.clock, kT0 + 600s);
    CHECK(fb.stats().informed == 0);
    CHECK(fa.stats().passive == fb.stats().passive);
    CHECK(fa.stats().aggressive == fb.stats().aggressive);
    CHECK(fa.stats().executions == fb.stats().executions);
}

TEST_CASE("bad informed settings are rejected") {
    Market m;
    ConstantFairValue fair{500};
    OrderFlowConfig c;
    c.symbol = kOpt;
    c.informed_share = 1.5;
    CHECK_THROWS_AS(OrderFlowGenerator(c, m.venue, fair, kT0), std::invalid_argument);
    c.informed_share = 0.5;
    c.informed_horizon = 0s;
    CHECK_THROWS_AS(OrderFlowGenerator(c, m.venue, fair, kT0), std::invalid_argument);
}

TEST_CASE("informed traders cost the market maker money: adverse selection") {
    double plain = 0.0, informed = 0.0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        BacktestConfig c;  // random-walk fair value: no optlib needed
        c.fair_seed = seed;
        c.flow.seed = seed;
        c.duration = 60min;
        plain += static_cast<double>(run_backtest(c).inventory_pnl);
        c.flow.informed_share = 0.5;
        const BacktestResult r = run_backtest(c);
        CHECK(r.flow.informed > 0);
        informed += static_cast<double>(r.inventory_pnl);
    }
    MESSAGE("inventory P&L over 4 hours: uninformed " << plain << ", half informed " << informed);
    // The fills look fine when they happen (edge is still positive), but the price then moves
    // against the position: the loss shows up as inventory P&L.
    CHECK(informed < plain);
}

TEST_CASE("mm_vol needs the optlib fair value") {
    BacktestConfig c;
    c.mm_vol = 0.14;
    CHECK_THROWS_AS(run_backtest(c), std::invalid_argument);
    c.fair_source = FairValueSource::Optlib;
    c.mm_vol = -0.1;
    CHECK_THROWS_AS(run_backtest(c), std::invalid_argument);
}

#ifdef MMSIM_WITH_OPTLIB
TEST_CASE("mm_vol equal to the market's vol changes nothing") {
    BacktestConfig c;
    c.fair_source = FairValueSource::Optlib;
    c.hedge.enabled = true;
    c.duration = 60min;
    const BacktestResult a = run_backtest(c);
    c.mm_vol = c.pricing.vol;
    const BacktestResult b = run_backtest(c);
    CHECK(a.total_pnl == b.total_pnl);
    CHECK(a.hedge_pnl == b.hedge_pnl);
    CHECK(a.mm_start_theo == b.mm_start_theo);
}

TEST_CASE("a market maker with the wrong vol quotes a wrong theo and earns less edge") {
    double right = 0.0, wrong = 0.0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        BacktestConfig c;
        c.fair_source = FairValueSource::Optlib;
        c.fair_seed = seed;
        c.flow.seed = seed;
        c.duration = 60min;
        right += static_cast<double>(run_backtest(c).edge_pnl);
        c.mm_vol = 0.14;  // the market prices at 15%
        const BacktestResult r = run_backtest(c);
        CHECK(r.mm_start_theo < r.start_theo);  // lower vol, cheaper option
        wrong += static_cast<double>(r.edge_pnl);
    }
    MESSAGE("edge over 4 hours: right vol " << right << ", vol 1 point too low " << wrong);
    CHECK(wrong < right);
}
#endif