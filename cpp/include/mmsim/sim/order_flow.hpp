#pragma once

#include <cstddef>
#include <chrono>
#include <cstdint>
#include <random>
#include <vector>
#include <functional>

#include "mmsim/sim/fair_value.hpp"
#include "mmsim/sim/sim_venue.hpp"
#include "mmsim/venue/clock.hpp"

namespace mmsim {

// How the simulated traders of one instrument behave.
struct OrderFlowConfig {
    Symbol symbol;
    double events_per_second = 5.0;  // average rate of new orders and cancels together
    double cancel_share = 0.3;       // share of events that cancel one of their resting orders
    double aggressive_share = 0.2;   // share of new orders that cross the spread (IOC)
    Price passive_min_offset = 1;    // passive orders rest this many ticks from fair value...
    Price passive_max_offset = 5;    // ...up to this many
    Price aggressive_reach = 3;      // aggressive orders accept prices this far past fair value
    Qty min_qty = 1;
    Qty max_qty = 10;
    // Informed traders: this share of the aggressive orders comes from traders who know the
    // fair value `informed_horizon` ahead. They buy when it is going up and sell when it is
    // going down, at any price up to that future value. 0 = everyone is uninformed.
    double informed_share = 0.0;
    std::chrono::nanoseconds informed_horizon = std::chrono::seconds{10};
    std::uint64_t seed = 1;
};

struct OrderFlowStats {
    std::size_t informed = 0;      // aggressive orders sent by informed traders
    std::size_t passive = 0;       // resting orders sent
    std::size_t aggressive = 0;    // IOC orders sent
    std::size_t cancels = 0;       // resting orders cancelled
    std::size_t executions = 0;    // trades caused by the generator's own orders
};

// Simulated traders for one instrument: they send orders to a SimVenue at random times,
// priced around a FairValueModel.
//
// Events arrive as a Poisson process: the gap to the next one is exponentially distributed
// with mean 1 / events_per_second. Each event is either a cancel of a random resting order
// of theirs, or a new order: passive (rests a few ticks from fair value on its side) or
// aggressive (IOC, priced past fair value, so it trades with the best quotes, including the
// strategy's). Same config and seed: exactly the same events.
class OrderFlowGenerator {
public:
    OrderFlowGenerator(OrderFlowConfig config, SimVenue& venue, FairValueModel& fair_value,
                       Timestamp start, FairValueModel* lookahead = nullptr);

    // Time of the next event.
    Timestamp next_event_time() const noexcept { return next_; }

    // Runs every event up to and including `end`, moving `clock` to each event's time so
    // that everything the venue reports carries that time. Leaves the clock at `end`.
    // If given, `after_each` runs after every event, still at that event's time: this is
    // where a backtest lets the strategy react.
    void run_until(ManualClock& clock, Timestamp end, const std::function<void(Timestamp)>& after_each = {});

    const OrderFlowStats& stats() const noexcept { return stats_; }
    std::size_t resting_orders() const noexcept { return resting_.size(); }

private:
    void fire(Timestamp t);
    void send_order(Timestamp t, Price fair);
    bool send_informed(Timestamp t, Price fair);
    void cancel_one();
    void schedule_after(Timestamp t);

    OrderFlowConfig config_;
    SimVenue& venue_;
    FairValueModel& fair_value_;
    FairValueModel* lookahead_;
    std::mt19937_64 rng_;
    Timestamp next_;
    ClientOrderId next_id_ = 1;
    std::vector<ClientOrderId> resting_;  // their orders that may still rest in the book
    OrderFlowStats stats_;
};

}  // namespace mmsim