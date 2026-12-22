#pragma once

#include <cstddef>

#include "mmsim/core/types.hpp"
#include "mmsim/core/options.hpp"

namespace mmsim {

// The market at one moment, as the attribution needs it: SPY, the option's fair value
// (unrounded, and rounded to a tick as the market maker's P&L uses it) and its Greeks,
// all from the market's own model (the true value in the simulation).
struct MarketSnapshot {
    Timestamp t{};
    double spot = 0.0;   // SPY, dollars
    double theo = 0.0;   // option fair value, dollars per share, unrounded
    Price fair = 0;      // the same rounded to a tick: what the P&L is marked at
    double delta = 0.0;  // per share
    double gamma = 0.0;  // per share per dollar of SPY
    double theta = 0.0;  // dollars per share per year (negative: time decay)
};

// Where a session's P&L came from, in dollars. Every line is measured against the market's
// fair value, and the lines add up exactly to the session's total P&L (total_pnl_hedged).
//
//   edge        spread earned when trading: how far each fill was from fair value
//   delta       options position x delta x SPY move: the direction bet
//   gamma       options position x gamma/2 x (SPY move)^2: curvature, gained when long options
//   theta       options position x theta x time: the time value lost (or earned, when short)
//   other       what the three Greeks do not explain: higher-order terms of bigger moves
//   ticks       the effect of marking at prices rounded to a tick instead of exact prices.
//               Edge is measured against the rounded fair value too, so edge + ticks is
//               (up to the last position's rounding) the edge against the exact fair value.
//   hedge move  SPY shares held x SPY move: the hedge's gain or loss
//   hedge cost  half spreads paid on SPY trades (a cost: subtracted)
//
// Two sums are worth reading on their own:
//   delta + hedge move  the direction risk left after hedging (near 0 if the hedge works)
//   gamma + theta       vol P&L: positive when SPY moved more than the option's price assumed
//                       (long options), the gamma-theta trade-off of Black-Scholes
//
// markout is not part of the sum: it measures adverse selection, how much fair value moved
// against each fill in the `markout_horizon` after it. That loss already sits inside delta
// (and gamma); markout shows how much of it came from trading with informed traders.
struct PnlAttribution {
    bool available = false;  // only with the optlib fair value (the other models have no Greeks)
    double edge = 0.0;
    double delta = 0.0;
    double gamma = 0.0;
    double theta = 0.0;
    double other = 0.0;
    double ticks = 0.0;
    double hedge_move = 0.0;
    double hedge_cost = 0.0;
    double markout = 0.0;
    std::size_t intervals = 0;

    double options() const noexcept { return delta + gamma + theta + other + ticks; }
    double total() const noexcept { return edge + options() + hedge_move - hedge_cost; }
};

// Builds a PnlAttribution one interval at a time. Call advance() with the market as it is
// now and the positions held since the previous call (before any trade made at this time):
// the P&L of an interval belongs to what was held during it.
class PnlAttributor {
public:
    static constexpr double kMultiplier = 100.0;  // shares per option contract

    explicit PnlAttributor(const MarketSnapshot& start) : prev_(start) { result_.available = true; }

    void advance(const MarketSnapshot& now, Qty options_held, double shares_held) {
        const double ds = now.spot - prev_.spot;
        const double dt = years_between(prev_.t, now.t);
        const double n = static_cast<double>(options_held) * kMultiplier;  // option position in shares

        const double d = n * prev_.delta * ds;
        const double g = n * 0.5 * prev_.gamma * ds * ds;
        const double th = n * prev_.theta * dt;
        // What the position made at exact prices, and as the P&L counts it: contracts x tick
        // change (1 tick on 1 contract = $1).
        const double exact = n * (now.theo - prev_.theo);
        const double marked = static_cast<double>(options_held) * static_cast<double>(now.fair - prev_.fair);

        result_.delta += d;
        result_.gamma += g;
        result_.theta += th;
        result_.other += exact - d - g - th;
        result_.ticks += marked - exact;
        result_.hedge_move += shares_held * ds;
        ++result_.intervals;
        prev_ = now;
    }

    PnlAttribution& result() noexcept { return result_; }

private:
    MarketSnapshot prev_;
    PnlAttribution result_;
};

}  // namespace mmsim