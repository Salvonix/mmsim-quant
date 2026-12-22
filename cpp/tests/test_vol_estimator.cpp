#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "mmsim/backtest/backtest.hpp"
#include "mmsim/sim/sim_venue.hpp"
#include "mmsim/strategy/simple_market_maker.hpp"
#include "mmsim/strategy/vol_estimator.hpp"

#ifdef MMSIM_WITH_OPTLIB
#include "mmsim/sim/optlib_fair_value.hpp"
#endif

using namespace mmsim;
using namespace std::chrono_literals;

namespace {

const Symbol kOpt = "SPY261218C00600000";
const Timestamp kT0{std::chrono::sys_days{std::chrono::year{2026} / 12 / 14} + 14h + 30min};

VolEstimatorConfig weight(double w) {
    VolEstimatorConfig c;
    c.enabled = true;
    c.weight = w;
    return c;
}

struct FixedValue final : FairValueModel {
    Price value = 500;
    Price fair_value(Timestamp) override { return value; }
};

// A venue, our market maker quoting 498 / 502, and a log of the market quotes it reports.
struct Desk {
    ManualClock clock{kT0};
    SimVenue venue{clock};
    FixedValue theo;
    SimpleMarketMaker mm;
    struct Seen {
        Price bid, ask;
    };
    std::vector<Seen> seen;

    Desk() : mm{config(), venue, theo} {
        venue.list_symbol(kOpt);
        venue.set_listener(&mm);
        mm.on_market_quote([this](Timestamp, Price bid, Price ask) { seen.push_back({bid, ask}); });
        venue.subscribe(kOpt);
        mm.decide(kT0);  // bid 498, ask 502
    }
    static MarketMakerConfig config() {
        MarketMakerConfig c;
        c.symbol = kOpt;
        return c;
    }
    void rest(ClientOrderId id, Side side, Price price) {
        REQUIRE(venue.submit_external({id, kOpt, side, price, 3}));
    }
};

}  // namespace

TEST_CASE("the estimate moves toward each reading by the weight") {
    VolEstimator e{weight(0.1), 0.14};
    CHECK(e.add(0.15));
    CHECK(e.vol() == doctest::Approx(0.141));  // 0.14 + 0.1 x (0.15 - 0.14)
    for (int i = 0; i < 200; ++i) e.add(0.15);
    CHECK(e.vol() == doctest::Approx(0.15).epsilon(1e-6));
    CHECK(e.samples() == 201);
}

TEST_CASE("nonsense readings are ignored") {
    VolEstimator e{weight(0.5), 0.15};
    CHECK_FALSE(e.add(0.001));  // below min_vol
    CHECK_FALSE(e.add(5.0));    // above max_vol
    CHECK_FALSE(e.add(std::nan("")));
    CHECK(e.vol() == 0.15);
    CHECK(e.rejected() == 3);
    CHECK(e.samples() == 0);
}

TEST_CASE("bad estimator settings are rejected") {
    CHECK_THROWS_AS(VolEstimator(weight(0.0), 0.15), std::invalid_argument);
    CHECK_THROWS_AS(VolEstimator(weight(1.5), 0.15), std::invalid_argument);
    CHECK_THROWS_AS(VolEstimator(weight(0.1), 0.0), std::invalid_argument);
}

TEST_CASE("the market maker reports other traders' quotes, never a mid that includes its own") {
    Desk d;
    // Only our own quotes are in the book: nothing to report.
    CHECK(d.seen.empty());

    // Others quote inside us on both sides: 499 / 501 is the market, without us.
    d.rest(1001, Side::Buy, 499);
    CHECK(d.seen.empty());  // the ask is still ours (502)
    d.rest(1002, Side::Sell, 501);
    REQUIRE(d.seen.size() == 1);
    CHECK(d.seen.back().bid == 499);
    CHECK(d.seen.back().ask == 501);

    // Another trader's bid that is worse than ours changes nothing at the top.
    d.rest(1003, Side::Buy, 497);
    CHECK(d.seen.size() == 2);  // a quote update still comes, top unchanged and clean
    CHECK(d.seen.back().bid == 499);

    // The inside bid leaves: our 498 is now the best bid, so the mid is partly ours.
    REQUIRE(d.venue.cancel_external(1001, kOpt));
    CHECK(d.seen.size() == 2);
}

TEST_CASE("vol estimation needs the optlib fair value") {
    BacktestConfig c;  // random walk
    c.vol_estimator.enabled = true;
    CHECK_THROWS_AS(run_backtest(c), std::invalid_argument);
}

#ifdef MMSIM_WITH_OPTLIB
TEST_CASE("implied vol of the model's own price is the model's vol") {
    ConstantSpot spot{600.0};
    auto contract = parse_occ(kOpt);
    REQUIRE(contract.has_value());
    OptlibFairValue fv{*contract, {}, spot};
    const double price = fv.theo(kT0);
    const auto iv = fv.implied_vol(price, kT0);
    REQUIRE(iv.has_value());
    CHECK(*iv == doctest::Approx(0.15).epsilon(1e-6));
    CHECK_FALSE(fv.implied_vol(0.0, kT0).has_value());
    CHECK_FALSE(fv.implied_vol(1000.0, kT0).has_value());  // above any possible call price

    fv.set_vol(0.20);
    CHECK(fv.vol() == 0.20);
    CHECK(fv.theo(kT0) > price);  // same time, higher vol: reprices at once
    CHECK_THROWS_AS(fv.set_vol(0.0), std::invalid_argument);
}

TEST_CASE("a market maker that starts at the wrong vol finds the market's and keeps trading") {
    double fixed_edge = 0.0, learning_edge = 0.0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        BacktestConfig c;
        c.fair_source = FairValueSource::Optlib;
        c.fair_seed = seed;
        c.flow.seed = seed;
        c.duration = 120min;
        c.mm_vol = 0.14;  // the market prices at 15%
        const BacktestResult fixed = run_backtest(c);
        CHECK(fixed.mm_final_vol == 0.14);
        fixed_edge += static_cast<double>(fixed.edge_pnl);

        c.vol_estimator.enabled = true;
        const BacktestResult r = run_backtest(c);
        CHECK(r.mm_start_vol == 0.14);
        CHECK(r.mm_final_vol == doctest::Approx(0.15).epsilon(0.03));  // within ~0.45 vol points
        CHECK(r.vol_readings > 1000);
        CHECK(r.mm.fills > 20 * fixed.mm.fills);  // trading, not stuck at its limit
        learning_edge += static_cast<double>(r.edge_pnl);
    }
    MESSAGE("edge over 4 x 2 hours starting at 14%: fixed " << fixed_edge << ", estimating " << learning_edge);
    CHECK(learning_edge > fixed_edge + 50000.0);
}

TEST_CASE("estimating vol does not change the market, only the market maker") {
    BacktestConfig c;
    c.fair_source = FairValueSource::Optlib;
    c.duration = 60min;
    const BacktestResult plain = run_backtest(c);
    c.vol_estimator.enabled = true;
    const BacktestResult r = run_backtest(c);
    CHECK(r.start_theo == plain.start_theo);
    CHECK(r.final_theo == plain.final_theo);  // the market's fair value is untouched
    CHECK(r.final_spot == plain.final_spot);
}
#endif