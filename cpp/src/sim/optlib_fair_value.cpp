// Compiled only with optlib (MMSIM_WITH_OPTLIB); empty otherwise.
#ifdef MMSIM_WITH_OPTLIB

#include "mmsim/sim/optlib_fair_value.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

#include <optlib/black_scholes.hpp>
#include <optlib/implied_vol.hpp>

namespace mmsim {

OptlibFairValue::OptlibFairValue(OptionContract contract, PricingInputs inputs, SpotPath& spot)
    : contract_(std::move(contract)), inputs_(inputs), spot_(spot), expiry_(expiry_close(contract_.expiry)) {}

void OptlibFairValue::update(Timestamp t) {
    if (priced_ && t <= last_) return;  // same time: cached; earlier time: keep the current value
    if (t < last_) t = last_;           // repricing after set_vol: time still never goes back
    priced_ = true;
    last_ = t;
    spot_value_ = spot_.spot(t);
    years_ = years_between(t, expiry_);

    const bool call = contract_.right == OptionRight::Call;
    if (years_ <= 0.0) {
        const double intrinsic = call ? spot_value_ - contract_.strike : contract_.strike - spot_value_;
        theo_ = std::max(intrinsic, 0.0);
        const double itm_delta = intrinsic > 0.0 ? (call ? 1.0 : -1.0) : 0.0;
        greeks_ = optlib::Greeks{itm_delta, 0.0, 0.0, 0.0, 0.0};
        return;
    }

    const optlib::OptionSpec spec{call ? optlib::OptionType::Call : optlib::OptionType::Put,
                                  optlib::ExerciseStyle::European, contract_.strike, years_};
    const optlib::MarketData mkt{spot_value_, inputs_.rate, inputs_.dividend_yield, inputs_.vol};
    const optlib::PricingResult r = optlib::bs_price(spec, mkt);
    theo_ = r.price;
    greeks_ = r.greeks;
}

Price OptlibFairValue::fair_value(Timestamp t) {
    update(t);
    return std::max<Price>(1, static_cast<Price>(std::llround(theo_ * kTicksPerDollar)));
}

double OptlibFairValue::theo(Timestamp t) {
    update(t);
    return theo_;
}

optlib::Greeks OptlibFairValue::greeks(Timestamp t) {
    update(t);
    return greeks_;
}

double OptlibFairValue::spot(Timestamp t) {
    update(t);
    return spot_value_;
}

double OptlibFairValue::years_to_expiry(Timestamp t) {
    update(t);
    return years_;
}

void OptlibFairValue::set_vol(double vol) {
    if (!(vol > 0.0)) throw std::invalid_argument("vol must be positive");
    if (vol == inputs_.vol) return;
    inputs_.vol = vol;
    priced_ = false;  // reprice at the next request, even for the same time
}

std::optional<double> OptlibFairValue::implied_vol(double price, Timestamp t) {
    update(t);
    if (years_ <= 0.0 || !(price > 0.0)) return std::nullopt;
    const bool call = contract_.right == OptionRight::Call;
    const optlib::OptionSpec spec{call ? optlib::OptionType::Call : optlib::OptionType::Put,
                                  optlib::ExerciseStyle::European, contract_.strike, years_};
    const optlib::IVResult r =
        optlib::implied_vol(price, spec, spot_value_, inputs_.rate, inputs_.dividend_yield, 1e-8);
    if (r.status != optlib::IVStatus::Ok) return std::nullopt;
    return r.sigma;
}

}  // namespace mmsim

#endif  // MMSIM_WITH_OPTLIB