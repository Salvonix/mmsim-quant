#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

#include "mmsim/core/types.hpp"

namespace mmsim {

// The book's own order id. The book knows nothing about venues or clients;
// SimVenue uses the client's order id here directly.
using OrderId = std::uint64_t;

enum class BookError : std::uint8_t {
    DuplicateId,   // an order with this id is already in the book
    UnknownOrder,  // no order with this id is in the book
    InvalidQty,    // qty <= 0, or a reduce that does not reduce
    InvalidPrice,  // price <= 0
};

// One trade between an incoming order (the taker) and a resting one (the maker).
// It happens at the maker's price: the resting order set the price.
struct Execution {
    OrderId taker;
    OrderId maker;
    Side taker_side;
    Price price;
    Qty qty;
    Qty taker_leaves;  // the taker's quantity still unfilled after this trade
    Qty maker_leaves;  // the maker's quantity still resting after this trade
};

struct AddResult {
    std::vector<Execution> executions;  // in the order they happened
    Qty rested = 0;                     // quantity left resting in the book
    Qty unfilled = 0;                   // quantity neither traded nor rested (IOC)
};

// A limit order book for one instrument, with price-time priority.
class OrderBook {
public:
    // Matches the order against the opposite side, best price first and oldest
    // order first at each price, while its limit price allows. What is left rests
    // at the back of the queue at its price, or, with rest_remainder = false (IOC),
    // is reported as unfilled.
    std::expected<AddResult, BookError> add(OrderId id, Side side, Price price, Qty qty,
                                            bool rest_remainder = true);

    // Removes an order; returns the quantity that was resting.
    std::expected<Qty, BookError> cancel(OrderId id);

    // Lowers a resting order's quantity in place, keeping its place in the queue.
    // new_qty must be positive and below the current quantity.
    std::expected<void, BookError> reduce(OrderId id, Qty new_qty);

    std::optional<Price> best_bid() const;
    std::optional<Price> best_ask() const;

    // Total quantity resting at one price on one side (0 if none).
    Qty depth_at(Side side, Price price) const;

    // Quantity resting for one order (0 if it is not in the book).
    Qty resting_qty(OrderId id) const;

    std::size_t order_count() const noexcept { return index_.size(); }
    std::size_t level_count(Side side) const noexcept {
        return side == Side::Buy ? bids_.size() : asks_.size();
    }

private:
    struct RestingOrder {
        OrderId id;
        Qty qty;
    };

    // All orders at one price, oldest first (time priority), plus their total.
    struct Level {
        std::list<RestingOrder> queue;
        Qty total = 0;
    };

    // Where an order lives, so cancel finds it without searching.
    // std::list iterators stay valid while other orders are added or removed.
    struct Locator {
        Side side;
        Price price;
        std::list<RestingOrder>::iterator it;
    };

    // Bids: highest price first. Asks: lowest price first.
    // So begin() is the best price on both sides.
    std::map<Price, Level, std::greater<>> bids_;
    std::map<Price, Level> asks_;
    std::unordered_map<OrderId, Locator> index_;

    template <class Levels>
    static Qty remove(Levels& levels, const Locator& loc);

    // Trades `remaining` against `levels` (the opposite side) while `crosses(level price)`.
    template <class Levels, class Crosses>
    void match(OrderId taker, Side taker_side, Qty& remaining, Levels& levels, Crosses crosses,
               std::vector<Execution>& out);
};

}  // namespace mmsim