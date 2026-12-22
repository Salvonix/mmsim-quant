#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "mmsim/core/types.hpp"

namespace mmsim {

// The state of a session at one moment, recorded every BacktestConfig::record_every.
// Money columns are cumulative since the start of the session, in dollars; the attribution
// columns (delta ... hedge_cost) are 0 without the optlib fair value.
struct SessionSample {
    Timestamp t{};
    double spot = 0.0;          // SPY (optlib only)
    Price fair = 0;             // the market's fair value of the option, ticks
    Price mm_theo = 0;          // the market maker's theo, ticks
    double mm_vol = 0.0;        // the vol the market maker prices with (optlib only)
    std::optional<Price> bid;   // the market maker's quotes, if any
    std::optional<Price> ask;
    Qty position = 0;           // options, contracts
    double hedge_shares = 0.0;  // SPY shares held by the hedge
    std::size_t fills = 0;      // the market maker's fills so far
    double pnl = 0.0;           // total P&L if everything were valued now, hedge included
    double edge = 0.0;          // spread earned
    double delta = 0.0;
    double gamma = 0.0;
    double theta = 0.0;
    double other = 0.0;
    double ticks = 0.0;
    double hedge_move = 0.0;
    double hedge_cost = 0.0;
};

// One of the market maker's fills.
struct FillRecord {
    Timestamp t{};
    Side side = Side::Buy;  // the market maker's side
    Price price = 0;
    Qty qty = 0;
    Price fair = 0;         // the market's fair value at that moment
    Qty position = 0;       // the market maker's position after the fill
};

// Seconds since the session's start: easier to plot than timestamps.
inline double seconds_since(Timestamp start, Timestamp t) {
    return std::chrono::duration<double>(t - start).count();
}

// CSV with a header row; one row per sample or fill. `start` turns times into seconds.
void write_samples_csv(std::ostream& out, const std::vector<SessionSample>& samples, Timestamp start);
void write_fills_csv(std::ostream& out, const std::vector<FillRecord>& fills, Timestamp start);

}  // namespace mmsim
