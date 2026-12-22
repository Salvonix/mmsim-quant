#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "mmsim/backtest/attribution.hpp"
#include "mmsim/backtest/recorder.hpp"
#include "mmsim/core/options.hpp"
#include "mmsim/sim/order_flow.hpp"
#include "mmsim/strategy/delta_hedger.hpp"
#include "mmsim/strategy/simple_market_maker.hpp"
#include "mmsim/strategy/vol_estimator.hpp"

namespace mmsim {

// Where the market's fair value comes from.
enum class FairValueSource : std::uint8_t {
    RandomWalk,  // the option price itself walks one tick at a time
    Constant,    // never moves: no price risk, P&L is all edge
    Optlib,      // SPY follows a random path; optlib prices the option from it (needs MMSIM_WITH_OPTLIB)
};

struct BacktestConfig {
    Symbol symbol = "SPY261218C00600000";
    // Monday 2026-12-14, 09:30 New York (14:30 UTC): the open, 4 days before the expiry.
    Timestamp start{std::chrono::sys_days{std::chrono::year{2026} / 12 / 14} + std::chrono::hours{14} +
                    std::chrono::minutes{30}};
    std::chrono::nanoseconds duration = std::chrono::minutes{390};  // one US session, 6h30

    FairValueSource fair_source = FairValueSource::RandomWalk;
    std::uint64_t fair_seed = 1;                                   // random walk or SPY path
    std::chrono::nanoseconds fair_step = std::chrono::seconds{1};  // one step of either

    // RandomWalk and Constant: the option's starting price.
    Price start_price = 500;  // $5.00

    // Optlib: SPY starts at spot_start and moves with spot_vol (GBM); the option is priced
    // with Black-Scholes using `pricing` (rate, dividend yield, implied vol).
    double spot_start = 600.0;
    double spot_vol = 0.15;
    PricingInputs pricing;
    // Optlib only: the vol the market maker prices with. 0 = the market's own (pricing.vol),
    // a perfect model. Anything else gives the market maker a wrong theo: it quotes around
    // its own price, hedges with its own delta, and its edge is measured against the
    // market's fair value, so the mistake shows up in the P&L.
    double mm_vol = 0.0;

    // Optlib only: the market maker estimates the market's vol from other traders' quotes
    // (see VolEstimator) and reprices with it, starting from mm_vol (or the market's vol).
    VolEstimatorConfig vol_estimator;

    // Optlib only: trade SPY to cancel the options' delta (see DeltaHedger).
    HedgeConfig hedge;

    // Optlib only: how long after each fill the markout (adverse selection) is measured.
    std::chrono::nanoseconds markout_horizon = std::chrono::seconds{10};

    // Event log: a SessionSample every record_every of simulated time, plus every fill.
    // 0 = off (the default: a session then keeps only its totals).
    std::chrono::nanoseconds record_every{0};

    OrderFlowConfig flow;    // its symbol is set to `symbol`
    MarketMakerConfig mm;    // its symbol is set to `symbol`
};

struct BacktestResult {
    OrderFlowStats flow;
    MarketMakerStats mm;
    Price start_theo = 0;            // market's fair value at the start
    Price mm_start_theo = 0;         // the market maker's theo at the start (differs with mm_vol)
    double mm_start_vol = 0.0;       // Optlib only: the vol the market maker priced with at the start
    double mm_final_vol = 0.0;       // ... and at the end (differs when it estimates vol)
    std::size_t vol_readings = 0;    // implied-vol readings the estimator used
    double start_spot = 0.0;         // Optlib only: SPY at the start and the end
    double final_spot = 0.0;
    Price final_theo = 0;
    Qty final_position = 0;
    std::int64_t cash = 0;
    std::int64_t total_pnl = 0;      // cash + final position at the final theo
    std::int64_t edge_pnl = 0;       // spread earned on fills
    std::int64_t inventory_pnl = 0;  // total - edge: from holding a position while theo moved

    // Delta hedge, in dollars (zero unless hedge.enabled).
    HedgeStats hedge;
    double final_hedge_shares = 0.0;
    double hedge_pnl = 0.0;         // SPY trades valued at the final spot, half spreads included
    double total_pnl_hedged = 0.0;  // total_pnl + hedge_pnl

    // Optlib only: where total_pnl_hedged came from (see PnlAttribution).
    PnlAttribution attribution;

    // The event log, when record_every > 0: samples in time order (the first at the start,
    // the last at the end) and the market maker's fills.
    std::vector<SessionSample> samples;
    std::vector<FillRecord> fill_log;
};

// Runs one session: a SimVenue with one book, simulated traders around the fair value,
// and the SimpleMarketMaker quoting around the same fair value. The market maker decides
// after every market event. Same config, same result.
// With hedge.enabled, a DeltaHedger rebalances SPY after every decision.
// Throws std::invalid_argument for FairValueSource::Optlib without optlib, when the
// symbol is not an OCC option symbol, or for hedge.enabled with another fair value source
// (only optlib gives a delta).
BacktestResult run_backtest(BacktestConfig config);

}  // namespace mmsim