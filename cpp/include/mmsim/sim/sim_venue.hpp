#pragma once

#include <unordered_map>
#include <unordered_set>

#include "mmsim/book/order_book.hpp"
#include "mmsim/venue/clock.hpp"
#include "mmsim/venue/venue.hpp"

namespace mmsim {

// The simulated exchange behind the Venue interface: one OrderBook per listed symbol.
//
// Every order sent here is matched in its symbol's book with price-time priority.
// Each trade produces a Fill for both sides, at the resting order's price. What is
// left rests (Day) or is cancelled (IOC). Subscribers get a QuoteUpdate whenever the
// top of the book may have changed, and a TradeUpdate for every trade.
class SimVenue final : public Venue {
public:
    explicit SimVenue(const Clock& clock);

    // Contracts that can be traded here. Orders for any other symbol are rejected.
    void list_symbol(const Symbol& symbol);

    // Venue
    void set_listener(VenueListener* listener) override;
    void send(const NewOrder& order) override;
    void cancel(ClientOrderId id) override;
    void modify(ClientOrderId id, Price new_price, Qty new_qty) override;
    void subscribe(const Symbol& symbol) override;

    // Inspection, for tests and the backtester.
    std::size_t open_order_count() const noexcept { return open_.size(); }
    bool is_open(ClientOrderId id) const { return open_.contains(id); }
    bool is_subscribed(const Symbol& symbol) const { return subscriptions_.contains(symbol); }
    const OrderBook* book(const Symbol& symbol) const;

private:
    struct OpenOrder {
        NewOrder order;  // as sent; price and qty change on modify
        Qty leaves;      // quantity still open
    };

    void reject(ClientOrderId id, RejectReason reason, std::string detail);

    // Turns the book's executions into Fill and TradeUpdate events, updates open orders,
    // then rests or cancels the remainder of `order` and publishes the new top of book.
    void report(const NewOrder& order, const AddResult& result);
    void publish_quote(const Symbol& symbol);

    const Clock& clock_;
    VenueListener* listener_ = nullptr;
    std::unordered_map<Symbol, OrderBook> books_;
    std::unordered_set<Symbol> subscriptions_;
    std::unordered_map<ClientOrderId, OpenOrder> open_;
    std::unordered_set<ClientOrderId> used_ids_;  // ids stay used after the order closes
};

}  // namespace mmsim