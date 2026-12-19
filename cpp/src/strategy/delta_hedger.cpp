#include "mmsim/strategy/delta_hedger.hpp"

#include <cmath>

namespace mmsim {

double DeltaHedger::target(Timestamp t, Qty option_position) const {
    // Whole shares: an exchange does not trade fractions of a share.
    return -std::round(static_cast<double>(option_position) * kMultiplier * delta_(t));
}

double DeltaHedger::rebalance(Timestamp t, Qty option_position) {
    const double qty = target(t, option_position) - shares_;
    if (std::abs(qty) <= config_.band_shares) return 0.0;

    const double spot = spot_(t);
    const double price = qty > 0.0 ? spot + config_.half_spread : spot - config_.half_spread;
    shares_ += qty;
    cash_ -= qty * price;  // buying spends cash, selling brings it in

    stats_.trades += 1;
    stats_.shares_traded += std::abs(qty);
    stats_.cost += std::abs(qty) * config_.half_spread;
    return qty;
}

}  // namespace mmsim