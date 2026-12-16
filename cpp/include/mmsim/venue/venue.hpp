#pragma once

#include "mmsim/venue/messages.hpp"

namespace mmsim {

// Receives everything a venue reports. The strategy implements this.
//
// Order events are pure virtual: a strategy that ignores a fill or a reject is a bug.
// Market data has empty defaults, so a component only overrides what it uses.
class VenueListener {
public:
    virtual ~VenueListener() = default;

    virtual void on_accepted(const OrderAccepted&) = 0;
    virtual void on_rejected(const OrderRejected&) = 0;
    virtual void on_fill(const Fill&) = 0;
    virtual void on_cancelled(const OrderCancelled&) = 0;
    virtual void on_modified(const OrderModified&) = 0;

    virtual void on_quote(const QuoteUpdate&) {}
    virtual void on_trade(const TradeUpdate&) {}
};

// Where orders go: the simulator, a replay, or a real broker (moomoo via OpenD).
//
// The calls only make requests. Every outcome, even an immediate one, arrives later
// as an event on the listener, because a real broker answers asynchronously. The
// simulator follows the same rule, so the strategy cannot tell them apart.
class Venue {
public:
    virtual ~Venue() = default;

    Venue() = default;
    Venue(const Venue&) = delete;             // a venue owns connections and open orders:
    Venue& operator=(const Venue&) = delete;  // copying one would duplicate them

    virtual void set_listener(VenueListener* listener) = 0;

    virtual void send(const NewOrder& order) = 0;
    virtual void cancel(ClientOrderId id) = 0;
    virtual void modify(ClientOrderId id, Price new_price, Qty new_qty) = 0;

    virtual void subscribe(const Symbol& symbol) = 0;
};

}  // namespace mmsim