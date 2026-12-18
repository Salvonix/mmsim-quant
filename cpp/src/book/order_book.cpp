#include "mmsim/book/order_book.hpp"

#include <algorithm>
#include <iterator>

namespace mmsim {

template <class Levels, class Crosses>
void OrderBook::match(OrderId taker, Side taker_side, Qty& remaining, Levels& levels, Crosses crosses,
                      std::vector<Execution>& out) {
    while (remaining > 0 && !levels.empty()) {
        auto level_it = levels.begin();  // best price on the opposite side
        if (!crosses(level_it->first)) break;
        Level& level = level_it->second;

        while (remaining > 0 && !level.queue.empty()) {
            RestingOrder& maker = level.queue.front();  // oldest order first
            const Qty traded = std::min(remaining, maker.qty);
            maker.qty -= traded;
            level.total -= traded;
            remaining -= traded;
            out.push_back({taker, maker.id, taker_side, level_it->first, traded, remaining, maker.qty});
            if (maker.qty == 0) {
                index_.erase(maker.id);
                level.queue.pop_front();
            }
        }
        if (level.queue.empty()) levels.erase(level_it);
    }
}

std::expected<AddResult, BookError> OrderBook::add(OrderId id, Side side, Price price, Qty qty,
                                                    bool rest_remainder) {
    if (qty <= 0) return std::unexpected(BookError::InvalidQty);
    if (price <= 0) return std::unexpected(BookError::InvalidPrice);
    if (index_.contains(id)) return std::unexpected(BookError::DuplicateId);

    AddResult result;
    Qty remaining = qty;

    // A buy trades with asks priced at or below its limit; a sell with bids at or above.
    if (side == Side::Buy) {
        match(id, side, remaining, asks_, [price](Price ask) { return ask <= price; }, result.executions);
    } else {
        match(id, side, remaining, bids_, [price](Price bid) { return bid >= price; }, result.executions);
    }

    if (remaining == 0) return result;
    if (!rest_remainder) {
        result.unfilled = remaining;
        return result;
    }

    // operator[] creates the level if this is the first order at this price.
    Level& level = (side == Side::Buy) ? bids_[price] : asks_[price];
    level.queue.push_back({id, remaining});
    level.total += remaining;
    index_.emplace(id, Locator{side, price, std::prev(level.queue.end())});
    result.rested = remaining;
    return result;
}

template <class Levels>
Qty OrderBook::remove(Levels& levels, const Locator& loc) {
    const auto level_it = levels.find(loc.price);
    Level& level = level_it->second;
    const Qty qty = loc.it->qty;
    level.total -= qty;
    level.queue.erase(loc.it);
    if (level.queue.empty()) levels.erase(level_it);  // no empty levels: begin() stays the best price
    return qty;
}

std::expected<Qty, BookError> OrderBook::cancel(OrderId id) {
    const auto found = index_.find(id);
    if (found == index_.end()) return std::unexpected(BookError::UnknownOrder);

    const Locator loc = found->second;
    index_.erase(found);
    return loc.side == Side::Buy ? remove(bids_, loc) : remove(asks_, loc);
}

std::expected<void, BookError> OrderBook::reduce(OrderId id, Qty new_qty) {
    const auto found = index_.find(id);
    if (found == index_.end()) return std::unexpected(BookError::UnknownOrder);
    const Locator& loc = found->second;
    if (new_qty <= 0 || new_qty >= loc.it->qty) return std::unexpected(BookError::InvalidQty);

    const Qty delta = loc.it->qty - new_qty;
    loc.it->qty = new_qty;
    if (loc.side == Side::Buy) {
        bids_.find(loc.price)->second.total -= delta;
    } else {
        asks_.find(loc.price)->second.total -= delta;
    }
    return {};
}

std::optional<Price> OrderBook::best_bid() const {
    if (bids_.empty()) return std::nullopt;
    return bids_.begin()->first;
}

std::optional<Price> OrderBook::best_ask() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
}

Qty OrderBook::depth_at(Side side, Price price) const {
    if (side == Side::Buy) {
        const auto it = bids_.find(price);
        return it == bids_.end() ? 0 : it->second.total;
    }
    const auto it = asks_.find(price);
    return it == asks_.end() ? 0 : it->second.total;
}

Qty OrderBook::resting_qty(OrderId id) const {
    const auto found = index_.find(id);
    return found == index_.end() ? 0 : found->second.it->qty;
}

}  // namespace mmsim