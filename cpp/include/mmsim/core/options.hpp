#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

#include "mmsim/core/types.hpp"

namespace mmsim {

enum class OptionRight : std::uint8_t { Call, Put };

// What an option symbol means. Parsed from the OCC symbol, e.g. "SPY261218C00600000":
// root SPY, expiry 2026-12-18, Call, strike 600.000.
struct OptionContract {
    std::string underlying;
    std::chrono::year_month_day expiry;
    OptionRight right = OptionRight::Call;
    double strike = 0.0;  // dollars
};

// Inputs a pricing model needs besides the spot price. All annualized, continuous rates.
struct PricingInputs {
    double rate = 0.04;             // risk-free rate
    double dividend_yield = 0.013;  // SPY pays about 1.3% a year
    double vol = 0.15;              // implied volatility used to price
};

// OCC format: root (1-6 chars), YYMMDD, C or P, strike x 1000 on 8 digits.
// Returns nullopt for anything else.
std::optional<OptionContract> parse_occ(std::string_view symbol);

// US equity options stop trading at 16:00 New York time on the expiry date. Returns that
// moment in UTC, with New York daylight saving time (EDT, UTC-4, from the second Sunday of
// March to the first Sunday of November; EST, UTC-5, otherwise).
Timestamp expiry_close(std::chrono::year_month_day expiry);

// Years from `now` to `until`, counting calendar time (365-day year), as the collector does.
// Negative once `until` has passed.
double years_between(Timestamp now, Timestamp until);

}  // namespace mmsim