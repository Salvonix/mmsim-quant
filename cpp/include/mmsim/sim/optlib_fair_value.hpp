#pragma once

// Needs optlib: configure with -DMMSIM_WITH_OPTLIB=ON.
#ifndef MMSIM_WITH_OPTLIB
#error "optlib_fair_value.hpp needs optlib: configure with -DMMSIM_WITH_OPTLIB=ON"
#endif

#include <optional>

#include <optlib/types.hpp>

#include "mmsim/core/options.hpp"
#include "mmsim/sim/fair_value.hpp"
#include "mmsim/sim/spot_path.hpp"

namespace mmsim {

// An option's fair value priced by optlib (Black-Scholes) from the underlying's price.
//
// At time t: S = spot.spot(t), T = years from t to the expiry close, then
// optlib::bs_price(K, T, S, r, q, vol). So the theo moves the way a real option does:
// by about delta x (move in SPY), and it loses time value as T shrinks.
//
// Same interface as the random walk, so the order flow and the strategy do not change.
// After the expiry close the option is worth its intrinsic value. A price is never below
// 1 tick, because a fair value of 0 would put the simulated traders' bids at 0 or below.
class OptlibFairValue final : public FairValueModel {
public:
    OptlibFairValue(OptionContract contract, PricingInputs inputs, SpotPath& spot);

    Price fair_value(Timestamp t) override;

    // The same price in dollars per share, before rounding to a tick.
    double theo(Timestamp t);

    // Per share, from optlib. Delta is what hedging will use: shares of SPY per share of option.
    // After expiry: delta 1 (or -1) in the money, 0 out of it, other Greeks 0.
    optlib::Greeks greeks(Timestamp t);

    double spot(Timestamp t);
    double years_to_expiry(Timestamp t);
    const OptionContract& contract() const { return contract_; }

    // The vol this model prices with. set_vol takes effect at the next price asked for.
    double vol() const noexcept { return inputs_.vol; }
    void set_vol(double vol);

    // The vol at which this option would be worth `price` dollars at time t (optlib's
    // implied_vol), or nullopt when no vol gives that price (e.g. below intrinsic value)
    // or the option has expired.
    std::optional<double> implied_vol(double price, Timestamp t);

private:
    void update(Timestamp t);

    OptionContract contract_;
    PricingInputs inputs_;
    SpotPath& spot_;
    Timestamp expiry_;

    // Cache: pricing is redone only when the time moves.
    bool priced_ = false;
    Timestamp last_{};
    double spot_value_ = 0.0;
    double years_ = 0.0;
    double theo_ = 0.0;
    optlib::Greeks greeks_;
};

}  // namespace mmsim