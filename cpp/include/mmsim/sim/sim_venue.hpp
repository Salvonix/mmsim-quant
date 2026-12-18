#pragma once

#include <unordered_map>
#include <unordered_set>

#include "mmsim/book/order_book.hpp"
#include "mmsim/venue/clock.hpp"
#include "mmsim/venue/venue.hpp"

namespace mmsim {

// The simulated exchange behind the Venue interface: one OrderBook per listed symbol.
//
// Two kinds of orders share the books:
//  - client orders, from the strategy through the Venue interface (send / cancel /
//    modify). The client gets every event about them: accepted, fills, cancelled...
//  - external orders, from simulated traders (the order-flow generator) through
//    submit_external / cancel_external. The client gets no events about them, only
//    their effect on the market: QuoteUpdate and TradeUpdate.
//
// Every order is matched with price-time priority. A trade involving a client order
// produces a Fill for that order, at the resting order's price.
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

    // ---- Simulated traders ------------------------------------------------------
    // External order ids live in their own range: the book sees id | kExternalIdBit,
    // so they can never clash with client ids. Client ids with this bit are rejected.
    static constexpr ClientOrderId kExternalIdBit = ClientOrderId{1} << 63;

    // Adds a simulated trader's order. Returns what happened in the book (trades,
    // quantity rested or left unfilled) so the generator can track its own orders.
    // The symbol must be listed: anything else is a programming error and throws.
    std::expected<AddResult, BookError> submit_external(const NewOrder& order);

    // Removes a simulated trader's resting order; returns the quantity removed.
    std::expected<Qty, BookError> cancel_external(ClientOrderId id, const Symbol& symbol);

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

    // Turns the book's executions into events and publishes the new top of book.
    // For a client order it also reports the taker's fills, keeps open orders up to
    // date and cancels an IOC remainder; for an external one only client makers hear.
    void report(const NewOrder& order, const AddResult& result, bool client_order);
    void publish_quote(const Symbol& symbol);

    const Clock& clock_;
    VenueListener* listener_ = nullptr;
    std::unordered_map<Symbol, OrderBook> books_;
    std::unordered_set<Symbol> subscriptions_;
    std::unordered_map<ClientOrderId, OpenOrder> open_;
    std::unordered_set<ClientOrderId> used_ids_;  // ids stay used after the order closes
};

}  // namespace mmsim