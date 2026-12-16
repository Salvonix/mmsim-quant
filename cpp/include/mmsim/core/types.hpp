#pragma once

#include <chrono> 
#include <cstdint>
#include <string>

namespace mmsim {

// Prices are integer ticks, never floating point: 1 tick = $0.01, so $5.25 is 525.
// Integer prices compare exactly, which matching depends on.
using Price = std::int64_t;
inline constexpr Price kTicksPerDollar = 100;

using Qty = std::int64_t;             // number of contracts (or shares)
using ClientOrderId = std::uint64_t;  // our own id; each venue maps it to its own
using Symbol = std::string;           // OCC option symbol, e.g. "SPY261218C00600000"

enum class Side : std::uint8_t { Buy, Sell };

// A point in time, UTC, nanosecond resolution. Comes from a Clock, never the system clock directly.
using Timestamp = std::chrono::sys_time<std::chrono::nanoseconds>;

}  // namespace mmsim