#pragma once

#include <cstddef>
#include <functional>
#include <utility>

#include "mmsim/core/types.hpp"

namespace mmsim {

struct HedgeConfig {
    bool enabled = false;
    // Rebalance only when the SPY position is more than this many shares away from the
    // target. Hedging every tiny delta change would pay the spread over and over.
    double band_shares = 100.0;
    // Half of SPY's bid-ask spread, in dollars per share: buying pays spot + this,
    // selling receives spot - this. SPY's spread is usually 1 cent, so half is $0.005.
    double half_spread = 0.005;
};

struct HedgeStats {
    std::size_t trades = 0;
    double shares_traded = 0.0;
    double cost = 0.0;  // dollars paid in half spreads, always >= 0
};

// Keeps a position in the underlying (SPY shares) that cancels the delta of an options position.
//
// One option contract is on 100 shares, so the options' delta in shares is
// position x 100 x delta. The hedge target is the opposite: -position x 100 x delta.
// Each call to rebalance() trades straight to the target if the gap is wider than the band.
//
// Hedge trades are filled at once at spot +/- half_spread: SPY is far more liquid than the
// option, so the simulation does not route them through an order book.
//
// The hedger knows nothing about how spot and delta are computed: the backtest passes
// functions, so it can be tested with plain numbers and used with any pricing model.
class DeltaHedger {
public:
    using PriceFn = std::function<double(Timestamp)>;  // dollars per share
    using DeltaFn = std::function<double(Timestamp)>;  // per share of option

    static constexpr double kMultiplier = 100.0;  // shares per option contract

    DeltaHedger(HedgeConfig config, PriceFn spot, DeltaFn delta)
        : config_(config), spot_(std::move(spot)), delta_(std::move(delta)) {}

    // The shares the hedge should hold for an options position at time t.
    double target(Timestamp t, Qty option_position) const;

    // Trades to the target if the gap is wider than the band. Returns the shares traded
    // (positive bought, negative sold, 0 when within the band).
    double rebalance(Timestamp t, Qty option_position);

    double shares() const noexcept { return shares_; }
    double cash() const noexcept { return cash_; }  // dollars, includes the half spreads paid
    const HedgeStats& stats() const noexcept { return stats_; }

    // Cash plus the shares valued at `spot`: what the hedge made or lost, costs included.
    double pnl(double spot) const noexcept { return cash_ + shares_ * spot; }

private:
    HedgeConfig config_;
    PriceFn spot_;
    DeltaFn delta_;
    double shares_ = 0.0;
    double cash_ = 0.0;
    HedgeStats stats_;
};

}  // namespace mmsim