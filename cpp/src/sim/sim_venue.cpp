#include "mmsim/sim/sim_venue.hpp"

#include <stdexcept>
#include <utility>

namespace mmsim {

SimVenue::SimVenue(const Clock& clock) : clock_(clock) {}

void SimVenue::list_symbol(const Symbol& symbol) { symbols_.insert(symbol); }

void SimVenue::set_listener(VenueListener* listener) { listener_ = listener; }

void SimVenue::reject(ClientOrderId id, RejectReason reason, std::string detail) {
    listener_->on_rejected({id, reason, std::move(detail), clock_.now()});
}

void SimVenue::send(const NewOrder& o) {
    if (listener_ == nullptr) {
        throw std::logic_error("SimVenue: set_listener() must be called before send()");
    }
    if (used_ids_.contains(o.id)) return reject(o.id, RejectReason::DuplicateId, "order id already used");
    if (!symbols_.contains(o.symbol)) return reject(o.id, RejectReason::UnknownSymbol, o.symbol);
    if (o.qty <= 0) return reject(o.id, RejectReason::InvalidQty, "qty must be positive");
    if (o.price <= 0) return reject(o.id, RejectReason::InvalidPrice, "price must be positive");

    used_ids_.insert(o.id);
    listener_->on_accepted({o.id, clock_.now()});

    // TODO(order book): match against the symbol's OrderBook here and send one
    // on_fill per execution, then rest whatever is left (or cancel it, for IOC).
    const Qty leaves = o.qty;

    if (o.tif == TimeInForce::IOC) {
        listener_->on_cancelled({o.id, leaves, clock_.now()});
        return;
    }
    open_.emplace(o.id, OpenOrder{o, leaves});
}

void SimVenue::cancel(ClientOrderId id) {
    const auto it = open_.find(id);
    if (it == open_.end()) return reject(id, RejectReason::UnknownOrder, "no open order with this id");
    const Qty leaves = it->second.leaves;
    open_.erase(it);  // TODO(order book): remove it from the book too
    listener_->on_cancelled({id, leaves, clock_.now()});
}

void SimVenue::modify(ClientOrderId id, Price new_price, Qty new_qty) {
    const auto it = open_.find(id);
    if (it == open_.end()) return reject(id, RejectReason::UnknownOrder, "no open order with this id");
    if (new_qty <= 0) return reject(id, RejectReason::InvalidQty, "qty must be positive");
    if (new_price <= 0) return reject(id, RejectReason::InvalidPrice, "price must be positive");

    // TODO(order book): a lower qty at the same price keeps queue priority; any other
    // change loses it, and a new price that crosses the spread trades.
    OpenOrder& open = it->second;
    open.order.price = new_price;
    open.order.qty = new_qty;
    open.leaves = new_qty;
    listener_->on_modified({id, new_price, new_qty, clock_.now()});
}

void SimVenue::subscribe(const Symbol& symbol) {
    // Market data starts flowing once the simulator publishes quotes for the symbol.
    subscriptions_.insert(symbol);
}

}  // namespace mmsim