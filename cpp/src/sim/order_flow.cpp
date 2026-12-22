#include "mmsim/sim/order_flow.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace mmsim {

OrderFlowGenerator::OrderFlowGenerator(OrderFlowConfig config, SimVenue& venue, FairValueModel& fair_value,
                                       Timestamp start, FairValueModel* lookahead)
    : config_(std::move(config)),
      venue_(venue),
      fair_value_(fair_value),
      lookahead_(lookahead),
      rng_(config_.seed),
      next_(start) {
    if (config_.events_per_second <= 0) throw std::invalid_argument("events_per_second must be positive");
    if (config_.min_qty <= 0 || config_.max_qty < config_.min_qty) throw std::invalid_argument("bad qty range");
    if (config_.passive_min_offset < 0 || config_.passive_max_offset < config_.passive_min_offset) {
        throw std::invalid_argument("bad passive offset range");
    }
    if (config_.informed_share < 0.0 || config_.informed_share > 1.0) {
        throw std::invalid_argument("informed_share must be between 0 and 1");
    }
    if (config_.informed_horizon <= std::chrono::nanoseconds{0}) {
        throw std::invalid_argument("informed_horizon must be positive");
    }
    if (venue_.book(config_.symbol) == nullptr) throw std::invalid_argument("symbol is not listed on the venue");
    schedule_after(start);
}

void OrderFlowGenerator::schedule_after(Timestamp t) {
    std::exponential_distribution<double> gap_seconds(config_.events_per_second);
    const auto gap = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::duration<double>(gap_seconds(rng_)));
    next_ = t + std::max(gap, std::chrono::nanoseconds{1});  // always move forward
}

void OrderFlowGenerator::run_until(ManualClock& clock, Timestamp end, const std::function<void(Timestamp)>& after_each) {
    while (next_ <= end) {
        const Timestamp t = next_;
        clock.set(t);
        fire(t);
        if (after_each) after_each(t);
        schedule_after(t);
    }
    clock.set(end);
}

void OrderFlowGenerator::fire(Timestamp t) {
    const Price fair = fair_value_.fair_value(t);
    std::bernoulli_distribution is_cancel(config_.cancel_share);
    if (!resting_.empty() && is_cancel(rng_)) {
        cancel_one();
    } else {
        send_order(t, fair);
    }
}

bool OrderFlowGenerator::send_informed(Timestamp t, Price fair) {
    const Price future = lookahead_->fair_value(t + config_.informed_horizon);
    if (future == fair) return false;  // nothing to gain: behave like everyone else

    // Buy if the fair value is going up, sell if it is going down, accepting any price up to
    // the future value: every trade at a better price is a sure profit in `horizon`.
    const Side side = future > fair ? Side::Buy : Side::Sell;
    std::uniform_int_distribution<Qty> qty(config_.min_qty, config_.max_qty);
    NewOrder order{next_id_++, config_.symbol, side, std::max<Price>(future, 1), qty(rng_), TimeInForce::IOC};
    const auto result = venue_.submit_external(order);
    if (!result) return true;
    stats_.executions += result->executions.size();
    ++stats_.aggressive;
    ++stats_.informed;
    return true;
}

void OrderFlowGenerator::send_order(Timestamp t, Price fair) {
    // Draw only when informed traders exist, so runs without them keep exactly the same
    // random numbers (and results) as before this option was added.
    if (lookahead_ != nullptr && config_.informed_share > 0.0) {
        std::bernoulli_distribution is_informed(config_.informed_share * config_.aggressive_share);
        if (is_informed(rng_) && send_informed(t, fair)) return;
    }

    std::bernoulli_distribution is_buy(0.5);
    std::bernoulli_distribution is_aggressive(config_.aggressive_share);
    std::uniform_int_distribution<Qty> qty(config_.min_qty, config_.max_qty);
    std::uniform_int_distribution<Price> offset(config_.passive_min_offset, config_.passive_max_offset);

    const Side side = is_buy(rng_) ? Side::Buy : Side::Sell;
    const bool aggressive = is_aggressive(rng_);
    const Price sign = (side == Side::Buy) ? 1 : -1;

    // Passive: on its own side of fair value (buys below, sells above).
    // Aggressive: past fair value on the other side, so it reaches the opposite quotes.
    Price price = aggressive ? fair + sign * config_.aggressive_reach : fair - sign * offset(rng_);
    price = std::max<Price>(price, 1);

    NewOrder order{next_id_++, config_.symbol, side, price, qty(rng_),
                   aggressive ? TimeInForce::IOC : TimeInForce::Day};
    const auto result = venue_.submit_external(order);
    if (!result) return;  // cannot happen with valid config; nothing to track

    stats_.executions += result->executions.size();
    if (aggressive) {
        ++stats_.aggressive;
    } else {
        ++stats_.passive;
        if (result->rested > 0) resting_.push_back(order.id);
    }
}

void OrderFlowGenerator::cancel_one() {
    const OrderBook& book = *venue_.book(config_.symbol);
    // Orders that were fully filled since are gone from the book: forget them, then pick.
    std::erase_if(resting_, [&book](ClientOrderId id) {
        return book.resting_qty(id | SimVenue::kExternalIdBit) == 0;
    });
    if (resting_.empty()) return;

    std::uniform_int_distribution<std::size_t> pick(0, resting_.size() - 1);
    const std::size_t i = pick(rng_);
    if (venue_.cancel_external(resting_[i], config_.symbol)) ++stats_.cancels;
    resting_[i] = resting_.back();
    resting_.pop_back();
}

}  // namespace mmsim