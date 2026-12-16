#pragma once

#include <unordered_map>
#include <unordered_set>

#include "mmsim/venue/clock.hpp"
#include "mmsim/venue/venue.hpp"

namespace mmsim {

// The simulated exchange behind the Venue interface.
//
// Skeleton stage: it validates orders, keeps track of open orders, and answers
// cancel / modify / subscribe through events, but it does not match yet. Orders
// rest until cancelled; an IOC order has nothing to trade against, so its open
// quantity is cancelled straight away. Matching arrives with the OrderBook (one
// book per symbol), at the point marked in send().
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

private:
    struct OpenOrder {
        NewOrder order;  // as sent; price and qty change on modify
        Qty leaves;      // quantity still open
    };

    void reject(ClientOrderId id, RejectReason reason, std::string detail);

    const Clock& clock_;
    VenueListener* listener_ = nullptr;
    std::unordered_set<Symbol> symbols_;
    std::unordered_set<Symbol> subscriptions_;
    std::unordered_map<ClientOrderId, OpenOrder> open_;
    std::unordered_set<ClientOrderId> used_ids_;  // ids stay used after the order closes
};

}  // namespace mmsim