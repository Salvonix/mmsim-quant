#include "mmsim/sim/sim_venue.hpp"

#include <stdexcept>
#include <utility>

namespace mmsim {

namespace {
Side opposite(Side s) { return s == Side::Buy ? Side::Sell : Side::Buy; }
}  // namespace

SimVenue::SimVenue(const Clock& clock) : clock_(clock) {}

void SimVenue::list_symbol(const Symbol& symbol) { books_.try_emplace(symbol); }

void SimVenue::set_listener(VenueListener* listener) { listener_ = listener; }

const OrderBook* SimVenue::book(const Symbol& symbol) const {
    const auto it = books_.find(symbol);
    return it == books_.end() ? nullptr : &it->second;
}

void SimVenue::reject(ClientOrderId id, RejectReason reason, std::string detail) {
    listener_->on_rejected({id, reason, std::move(detail), clock_.now()});
}

void SimVenue::send(const NewOrder& o) {
    if (listener_ == nullptr) {
        throw std::logic_error("SimVenue: set_listener() must be called before send()");
    }
    if ((o.id & kExternalIdBit) != 0) return reject(o.id, RejectReason::VenueError, "order id range is reserved");
    if (used_ids_.contains(o.id)) return reject(o.id, RejectReason::DuplicateId, "order id already used");
    const auto book_it = books_.find(o.symbol);
    if (book_it == books_.end()) return reject(o.id, RejectReason::UnknownSymbol, o.symbol);
    if (o.qty <= 0) return reject(o.id, RejectReason::InvalidQty, "qty must be positive");
    if (o.price <= 0) return reject(o.id, RejectReason::InvalidPrice, "price must be positive");

    used_ids_.insert(o.id);
    listener_->on_accepted({o.id, clock_.now()});

    const bool rest = (o.tif == TimeInForce::Day);
    const auto result = book_it->second.add(o.id, o.side, o.price, o.qty, rest);
    // The checks above match the book's own, so add() cannot fail here.
    if (!result) throw std::logic_error("SimVenue: order book refused a validated order");
    report(o, *result, true);
}

std::expected<AddResult, BookError> SimVenue::submit_external(const NewOrder& o) {
    const auto book_it = books_.find(o.symbol);
    if (book_it == books_.end()) throw std::logic_error("SimVenue: external order for unlisted symbol " + o.symbol);

    NewOrder tagged = o;
    tagged.id = o.id | kExternalIdBit;
    auto result = book_it->second.add(tagged.id, o.side, o.price, o.qty, o.tif == TimeInForce::Day);
    if (result) report(tagged, *result, false);
    return result;
}

std::expected<Qty, BookError> SimVenue::cancel_external(ClientOrderId id, const Symbol& symbol) {
    const auto book_it = books_.find(symbol);
    if (book_it == books_.end()) throw std::logic_error("SimVenue: external cancel for unlisted symbol " + symbol);
    auto removed = book_it->second.cancel(id | kExternalIdBit);
    if (removed) publish_quote(symbol);
    return removed;
}

void SimVenue::report(const NewOrder& o, const AddResult& result, bool client_order) {
    const bool subscribed = listener_ != nullptr && subscriptions_.contains(o.symbol);
    const Timestamp now = clock_.now();

    for (const Execution& e : result.executions) {
        if (client_order) listener_->on_fill({o.id, o.symbol, o.side, e.price, e.qty, e.taker_leaves, now});

        // The resting side of the trade: only the client's orders are in open_, so a
        // simulated trader's resting order produces no fill event.
        if (const auto maker = open_.find(e.maker); maker != open_.end()) {
            listener_->on_fill({e.maker, o.symbol, opposite(o.side), e.price, e.qty, e.maker_leaves, now});
            maker->second.leaves = e.maker_leaves;
            if (e.maker_leaves == 0) open_.erase(maker);
        }
        if (subscribed) listener_->on_trade({o.symbol, e.price, e.qty, now});
    }

    if (!client_order) {
        publish_quote(o.symbol);
        return;
    }
    if (result.rested > 0) {
        NewOrder resting = o;
        resting.qty = result.rested;
        open_.insert_or_assign(o.id, OpenOrder{resting, result.rested});
    } else {
        open_.erase(o.id);  // fully filled (or, after a modify, nothing left)
    }
    if (result.unfilled > 0) listener_->on_cancelled({o.id, result.unfilled, now});

    publish_quote(o.symbol);
}

void SimVenue::cancel(ClientOrderId id) {
    const auto it = open_.find(id);
    if (it == open_.end()) return reject(id, RejectReason::UnknownOrder, "no open order with this id");
    const Symbol symbol = it->second.order.symbol;

    const auto removed = books_.at(symbol).cancel(id);
    const Qty leaves = removed ? *removed : it->second.leaves;
    open_.erase(it);
    listener_->on_cancelled({id, leaves, clock_.now()});
    publish_quote(symbol);
}

void SimVenue::modify(ClientOrderId id, Price new_price, Qty new_qty) {
    const auto it = open_.find(id);
    if (it == open_.end()) return reject(id, RejectReason::UnknownOrder, "no open order with this id");
    if (new_qty <= 0) return reject(id, RejectReason::InvalidQty, "qty must be positive");
    if (new_price <= 0) return reject(id, RejectReason::InvalidPrice, "price must be positive");

    OpenOrder& open = it->second;
    OrderBook& book = books_.at(open.order.symbol);

    // Same price and no more quantity: change it in place and keep the place in the queue.
    if (new_price == open.order.price && new_qty <= open.leaves) {
        if (new_qty < open.leaves) (void)book.reduce(id, new_qty);
        open.order.qty = new_qty;
        open.leaves = new_qty;
        listener_->on_modified({id, new_price, new_qty, clock_.now()});
        publish_quote(open.order.symbol);
        return;
    }

    // Any other change: the order goes to the back of the queue at its new price, as on a
    // real exchange, and may trade at once if the new price crosses the spread.
    (void)book.cancel(id);
    NewOrder replacement = open.order;
    replacement.price = new_price;
    replacement.qty = new_qty;
    listener_->on_modified({id, new_price, new_qty, clock_.now()});
    const auto result = book.add(id, replacement.side, new_price, new_qty, true);
    if (!result) throw std::logic_error("SimVenue: order book refused a validated modify");
    report(replacement, *result, true);
}

void SimVenue::subscribe(const Symbol& symbol) {
    subscriptions_.insert(symbol);
    if (books_.contains(symbol)) publish_quote(symbol);  // the current top of book, at once
}

void SimVenue::publish_quote(const Symbol& symbol) {
    if (listener_ == nullptr || !subscriptions_.contains(symbol)) return;
    const OrderBook& b = books_.at(symbol);
    const auto bid = b.best_bid();
    const auto ask = b.best_ask();
    listener_->on_quote({symbol,
                         bid.value_or(0), bid ? b.depth_at(Side::Buy, *bid) : 0,
                         ask.value_or(0), ask ? b.depth_at(Side::Sell, *ask) : 0,
                         clock_.now()});
}

}  // namespace mmsim