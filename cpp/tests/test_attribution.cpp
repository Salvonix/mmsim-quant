#include <doctest/doctest.h>

#include <chrono>
#include <cmath>

#include "mmsim/backtest/attribution.hpp"
#include "mmsim/backtest/backtest.hpp"

using namespace mmsim;
using namespace std::chrono_literals;

namespace {

const Timestamp kT0{std::chrono::sys_days{std::chrono::year{2026} / 12 / 14} + 14h + 30min};

MarketSnapshot snap(Timestamp t, double spot, double theo, double delta, double gamma, double theta) {
    return MarketSnapshot{t, spot, theo, static_cast<Price>(std::llround(theo * 100)), delta, gamma, theta};
}

}  // namespace

TEST_CASE("one interval splits into delta, gamma, theta, the rest and tick rounding") {
    // Long 10 contracts (1000 shares' worth) of a call with delta 0.5, gamma 0.04, theta -36.5/yr.
    PnlAttributor a{snap(kT0, 600.0, 3.981, 0.5, 0.04, -36.5)};
    // One day later SPY is up $2 and the option is worth 4.954.
    const Timestamp t1 = kT0 + 24h;
    a.advance(snap(t1, 602.0, 4.954, 0.55, 0.04, -36.5), 10, -500.0);
    const PnlAttribution& r = a.result();

    CHECK(r.delta == doctest::Approx(1000 * 0.5 * 2.0));          // 1000
    CHECK(r.gamma == doctest::Approx(1000 * 0.5 * 0.04 * 4.0));   // 80
    CHECK(r.theta == doctest::Approx(1000 * -36.5 / 365.0));      // -100
    const double exact = 1000 * (4.954 - 3.981);                  // 973
    CHECK(r.other == doctest::Approx(exact - 1000 - 80 + 100));   // -7: what the Greeks miss
    CHECK(r.ticks == doctest::Approx(10 * (495 - 398) - exact));  // 970 marked vs 973 exact: -3
    CHECK(r.hedge_move == doctest::Approx(-500 * 2.0));           // the hedge lost 1000
    CHECK(r.options() == doctest::Approx(970.0));                 // what the P&L counts
    CHECK(r.intervals == 1);
}

TEST_CASE("nothing held, nothing attributed") {
    PnlAttributor a{snap(kT0, 600.0, 4.0, 0.5, 0.04, -36.5)};
    a.advance(snap(kT0 + 1h, 610.0, 9.0, 0.7, 0.03, -30.0), 0, 0.0);
    CHECK(a.result().options() == 0.0);
    CHECK(a.result().hedge_move == 0.0);
}

TEST_CASE("no attribution without the optlib fair value") {
    BacktestConfig c;  // random walk: no Greeks
    c.duration = 10min;
    CHECK_FALSE(run_backtest(c).attribution.available);
}

#ifdef MMSIM_WITH_OPTLIB
namespace {

BacktestConfig optlib_session(std::uint64_t seed) {
    BacktestConfig c;
    c.fair_source = FairValueSource::Optlib;
    c.fair_seed = seed;
    c.flow.seed = seed;
    c.duration = 120min;
    return c;
}

}  // namespace

TEST_CASE("the attribution adds up exactly to the session's P&L, whatever is switched on") {
    BacktestConfig plain = optlib_session(1);
    BacktestConfig hedged = plain;
    hedged.hedge.enabled = true;
    hedged.hedge.band_shares = 500;
    BacktestConfig everything = hedged;
    everything.flow.informed_share = 0.3;
    everything.mm.skew_per_contract = 0.1;
    everything.mm_vol = 0.14;
    everything.vol_estimator.enabled = true;

    for (const BacktestConfig& c : {plain, hedged, everything}) {
        const BacktestResult r = run_backtest(c);
        const PnlAttribution& a = r.attribution;
        REQUIRE(a.available);
        CHECK(a.total() == doctest::Approx(r.total_pnl_hedged).epsilon(1e-9));
        CHECK(a.edge == static_cast<double>(r.edge_pnl));
        CHECK(a.hedge_cost == doctest::Approx(r.hedge.cost));
        // Steps of a fraction of a second: the Greeks explain the moves almost exactly.
        CHECK(std::abs(a.other) < 0.01 * (std::abs(a.delta) + 100.0));
        CHECK(a.intervals > 1000);
    }
}

TEST_CASE("the hedge cancels most of the options' delta P&L") {
    double unhedged = 0.0, left = 0.0;
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
        BacktestConfig c = optlib_session(seed);
        c.hedge.enabled = true;
        c.hedge.band_shares = 100;
        const PnlAttribution a = run_backtest(c).attribution;
        unhedged += std::abs(a.delta);
        left += std::abs(a.delta + a.hedge_move);
    }
    MESSAGE("|options delta P&L| " << unhedged << ", left after the hedge " << left);
    CHECK(left < 0.5 * unhedged);
}

TEST_CASE("informed traders show up as a worse markout") {
    double plain = 0.0, informed = 0.0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        BacktestConfig c = optlib_session(seed);
        plain += run_backtest(c).attribution.markout;
        c.flow.informed_share = 0.5;
        informed += run_backtest(c).attribution.markout;
    }
    MESSAGE("markout over 4 x 2 hours: uninformed " << plain << ", half informed " << informed);
    CHECK(informed < plain);
}
#endif