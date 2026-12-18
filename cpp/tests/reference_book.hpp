#pragma once

// A deliberately simple order book, used only by the tests as a "test oracle".
//
// It keeps every resting order in one vector and, to match, scans the whole vector
// for the best opposite order each time. That is slow (O(n) per step) but short
// enough to check by reading, so when OrderBook and ReferenceBook disagree, the
// bug is in OrderBook. It mirrors OrderBook's public interface and error rules.

#include <algorithm>
#include <cstdint>
#include <expected>
#include <optional>
#include <vector>

#include "mmsim/book/order_book.hpp"

namespace mmsim::testing {

class ReferenceBook {
public:
    std::expected<AddResult, BookError> add(OrderId id, Side side, Price price, Qty qty,
                                            bool rest_remainder = true) {
        if (qty <= 0) return std::unexpected(BookError::InvalidQty);
        if (price <= 0) return std::unexpected(BookError::InvalidPrice);
        if (find(id) != orders_.end()) return std::unexpected(BookError::DuplicateId);

        AddResult result;
        Qty remaining = qty;
        while (remaining > 0) {
            const auto maker = best_opposite(side, price);
            if (maker == orders_.end()) break;
            const Qty traded = std::min(remaining, maker->qty);
            maker->qty -= traded;
            remaining -= traded;
            result.executions.push_back({id, maker->id, side, maker->price, traded, remaining, maker->qty});
            if (maker->qty == 0) orders_.erase(maker);
        }

        if (remaining == 0) return result;
        if (!rest_remainder) {
            result.unfilled = remaining;
            return result;
        }
        orders_.push_back({id, side, price, remaining, next_seq_++});
        result.rested = remaining;
        return result;
    }

    std::expected<Qty, BookError> cancel(OrderId id) {
        const auto it = find(id);
        if (it == orders_.end()) return std::unexpected(BookError::UnknownOrder);
        const Qty qty = it->qty;
        orders_.erase(it);
        return qty;
    }

    std::expected<void, BookError> reduce(OrderId id, Qty new_qty) {
        const auto it = find(id);
        if (it == orders_.end()) return std::unexpected(BookError::UnknownOrder);
        if (new_qty <= 0 || new_qty >= it->qty) return std::unexpected(BookError::InvalidQty);
        it->qty = new_qty;  // seq unchanged: keeps its place in the queue
        return {};
    }

    std::optional<Price> best_bid() const { return best(Side::Buy); }
    std::optional<Price> best_ask() const { return best(Side::Sell); }

    Qty depth_at(Side side, Price price) const {
        Qty total = 0;
        for (const Order& o : orders_) {
            if (o.side == side && o.price == price) total += o.qty;
        }
        return total;
    }

    Qty resting_qty(OrderId id) const {
        const auto it = std::find_if(orders_.begin(), orders_.end(), [id](const Order& o) { return o.id == id; });
        return it == orders_.end() ? 0 : it->qty;
    }

    std::size_t order_count() const noexcept { return orders_.size(); }

private:
    struct Order {
        OrderId id;
        Side side;
        Price price;
        Qty qty;
        std::uint64_t seq;  // arrival order: lower = earlier = first in line
    };

    std::vector<Order>::iterator find(OrderId id) {
        return std::find_if(orders_.begin(), orders_.end(), [id](const Order& o) { return o.id == id; });
    }

    // The resting order an incoming order trades with next: best price, then earliest.
    std::vector<Order>::iterator best_opposite(Side taker_side, Price limit) {
        auto best = orders_.end();
        for (auto it = orders_.begin(); it != orders_.end(); ++it) {
            if (it->side == taker_side) continue;
            const bool crosses = taker_side == Side::Buy ? it->price <= limit : it->price >= limit;
            if (!crosses) continue;
            if (best == orders_.end()) {
                best = it;
                continue;
            }
            const bool better_price = taker_side == Side::Buy ? it->price < best->price : it->price > best->price;
            if (better_price || (it->price == best->price && it->seq < best->seq)) best = it;
        }
        return best;
    }

    std::optional<Price> best(Side side) const {
        std::optional<Price> result;
        for (const Order& o : orders_) {
            if (o.side != side) continue;
            if (!result || (side == Side::Buy ? o.price > *result : o.price < *result)) result = o.price;
        }
        return result;
    }

    std::vector<Order> orders_;
    std::uint64_t next_seq_ = 0;
};

}  // namespace mmsim::testing