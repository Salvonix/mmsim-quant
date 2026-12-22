#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <stdexcept>

#include "mmsim/backtest/backtest.hpp"
#include "mmsim/strategy/delta_hedger.hpp"

using namespace mmsim;
using namespace std::chrono_literals;

namespace {

const Timestamp kT0{std::chrono::sys_days{std::chrono::year{2026} / 12 / 14} + 14h + 30min};

// Spot and delta set by hand, read by the hedger through its two functions.
struct Market {
    double spot = 600.0;
    double delta = 0.5;
    DeltaHedger hedger(HedgeConfig c) {
        return DeltaHedger{c, [this](Timestamp) { return spot; }, [this](Timestamp) { return delta; }};
    }
};

HedgeConfig config(double band = 100.0, double half_spread = 0.005) {
    HedgeConfig c;
    c.enabled = true;
    c.band_shares = band;
    c.half_spread = half_spread;
    return c;
}

}  // namespace

TEST_CASE("the hedge target cancels the options' delta: -contracts x 100 x delta") {
    Market m;
    DeltaHedger h = m.hedger(config());
    CHECK(h.target(kT0, 10) == -500.0);   // long 10 calls at delta 0.5: short 500 SPY
    CHECK(h.target(kT0, -10) == 500.0);   // short them: long 500 SPY
    CHECK(h.target(kT0, 0) == 0.0);
    m.delta = -0.3;                       // a put
    CHECK(h.target(kT0, 10) == 300.0);
    m.delta = 0.12345;
    CHECK(h.target(kT0, 1) == -12.0);     // whole shares
}

TEST_CASE("rebalancing trades to the target at spot +/- half the spread") {
    Market m;
    DeltaHedger h = m.hedger(config(100.0, 0.01));

    CHECK(h.rebalance(kT0, 10) == -500.0);   // sell 500 at 599.99
    CHECK(h.shares() == -500.0);
    CHECK(h.cash() == doctest::Approx(500 * 599.99));
    CHECK(h.stats().trades == 1);
    CHECK(h.stats().cost == doctest::Approx(5.0));

    CHECK(h.rebalance(kT0 + 1s, 0) == 500.0);  // options gone: buy the 500 back at 600.01
    CHECK(h.shares() == 0.0);
    // Round trip at an unchanged spot loses exactly the two half spreads.
    CHECK(h.pnl(600.0) == doctest::Approx(-10.0));
    CHECK(h.stats().cost == doctest::Approx(10.0));
    CHECK(h.stats().shares_traded == 1000.0);
}

TEST_CASE("inside the band the hedger does not trade") {
    Market m;
    DeltaHedger h = m.hedger(config(100.0));
    h.rebalance(kT0, 10);           // short 500
    m.delta = 0.58;                 // target -580: 80 shares away, inside the band
    CHECK(h.rebalance(kT0 + 1s, 10) == 0.0);
    CHECK(h.shares() == -500.0);
    m.delta = 0.62;                 // target -620: 120 away, outside: goes all the way
    CHECK(h.rebalance(kT0 + 2s, 10) == -120.0);
    CHECK(h.shares() == -620.0);
    CHECK(h.stats().trades == 2);
}

TEST_CASE("a hedged position barely cares where spot goes") {
    // Long 10 calls at delta 0.5 = long 500 shares' worth of SPY. Hedge: short 500.
    // Spot +$2: the calls make about 10 x 100 x 0.5 x 2 = $1000, the hedge loses $1000.
    Market m;
    DeltaHedger h = m.hedger(config(0.0, 0.0));
    h.rebalance(kT0, 10);
    const double options_gain = 10 * 100 * 0.5 * 2.0;
    const double hedge_gain = h.pnl(602.0) - h.pnl(600.0);
    CHECK(options_gain + hedge_gain == doctest::Approx(0.0));
}

TEST_CASE("hedging needs a delta: only with the optlib fair value") {
    BacktestConfig c;
    c.hedge.enabled = true;
    c.fair_source = FairValueSource::RandomWalk;
    CHECK_THROWS_AS(run_backtest(c), std::invalid_argument);
}

#ifdef MMSIM_WITH_OPTLIB
TEST_CASE("a hedged session: the hedge offsets most of the inventory P&L") {
    double unhedged = 0.0, residual = 0.0;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        BacktestConfig c;
        c.fair_source = FairValueSource::Optlib;
        c.fair_seed = seed;
        c.flow.seed = seed;
        c.hedge.enabled = true;
        const BacktestResult r = run_backtest(c);

        // The hedge itself changes nothing in the options trading.
        BacktestConfig plain = c;
        plain.hedge.enabled = false;
        const BacktestResult p = run_backtest(plain);
        CHECK(p.total_pnl == r.total_pnl);
        CHECK(p.hedge.trades == 0);
        CHECK(p.total_pnl_hedged == doctest::Approx(static_cast<double>(p.total_pnl)));

        CHECK(r.hedge.trades > 0);
        CHECK(r.hedge.cost > 0.0);
        CHECK(r.total_pnl_hedged == doctest::Approx(r.total_pnl + r.hedge_pnl));
        unhedged += std::abs(static_cast<double>(r.inventory_pnl));
        residual += std::abs(static_cast<double>(r.inventory_pnl) + r.hedge_pnl + r.hedge.cost);
    }
    // Without costs, options inventory + hedge is what delta does not explain (gamma, theta,
    // the band, rounding to ticks): far smaller than the unhedged inventory P&L.
    MESSAGE("unhedged |inventory| " << unhedged << ", hedged residual " << residual);
    CHECK(residual < 0.5 * unhedged);
}
#endif