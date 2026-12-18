#include <doctest/doctest.h>

#include <chrono>
#include <stdexcept>
#include <vector>

#include "mmsim/sim/sim_venue.hpp"

using namespace mmsim;
using namespace std::chrono_literals;

namespace {

struct Events final : VenueListener {
    std::vector<OrderAccepted> accepted;
    std::vector<OrderRejected> rejected;
    std::vector<Fill> fills;
    std::vector<OrderCancelled> cancelled;
    std::vector<OrderModified> modified;

    void on_accepted(const OrderAccepted& e) override { accepted.push_back(e); }
    void on_rejected(const OrderRejected& e) override { rejected.push_back(e); }
    void on_fill(const Fill& e) override { fills.push_back(e); }
    void on_cancelled(const OrderCancelled& e) override { cancelled.push_back(e); }
    void on_modified(const OrderModified& e) override { modified.push_back(e); }
};

const Symbol kCall = "SPY261218C00600000";

struct Fixture {
    ManualClock clock{Timestamp{100s}};
    SimVenue venue{clock};
    Events events;

    Fixture() {
        venue.list_symbol(kCall);
        venue.set_listener(&events);
    }
};

}  // namespace

TEST_CASE("a valid day order is accepted and rests") {
    Fixture f;
    f.venue.send({1, kCall, Side::Buy, 520, 5});
    REQUIRE(f.events.accepted.size() == 1);
    CHECK(f.events.accepted[0].ts == Timestamp{100s});
    CHECK(f.events.rejected.empty());
    CHECK(f.venue.is_open(1));
    CHECK(f.venue.open_order_count() == 1);
}

TEST_CASE("invalid orders are rejected with the right reason") {
    Fixture f;
    f.venue.send({1, "NOT_LISTED", Side::Buy, 520, 5});
    f.venue.send({2, kCall, Side::Buy, 520, 0});
    f.venue.send({3, kCall, Side::Buy, 0, 5});
    f.venue.send({4, kCall, Side::Buy, 520, 5});
    f.venue.send({4, kCall, Side::Sell, 530, 5});  // same id again

    REQUIRE(f.events.rejected.size() == 4);
    CHECK(f.events.rejected[0].reason == RejectReason::UnknownSymbol);
    CHECK(f.events.rejected[1].reason == RejectReason::InvalidQty);
    CHECK(f.events.rejected[2].reason == RejectReason::InvalidPrice);
    CHECK(f.events.rejected[3].reason == RejectReason::DuplicateId);
    CHECK(f.events.accepted.size() == 1);
    CHECK(f.venue.open_order_count() == 1);
}

TEST_CASE("cancel removes an open order and reports what was open") {
    Fixture f;
    f.venue.send({1, kCall, Side::Sell, 530, 4});
    f.clock.advance(5ms);
    f.venue.cancel(1);
    REQUIRE(f.events.cancelled.size() == 1);
    CHECK(f.events.cancelled[0].cancelled_qty == 4);
    CHECK(f.events.cancelled[0].ts == Timestamp{100s} + 5ms);
    CHECK_FALSE(f.venue.is_open(1));

    f.venue.cancel(1);  // already gone
    REQUIRE(f.events.rejected.size() == 1);
    CHECK(f.events.rejected[0].reason == RejectReason::UnknownOrder);
}

TEST_CASE("a cancelled order's id cannot be reused") {
    Fixture f;
    f.venue.send({1, kCall, Side::Buy, 520, 1});
    f.venue.cancel(1);
    f.venue.send({1, kCall, Side::Buy, 520, 1});
    REQUIRE(f.events.rejected.size() == 1);
    CHECK(f.events.rejected[0].reason == RejectReason::DuplicateId);
}

TEST_CASE("modify changes price and qty, or rejects") {
    Fixture f;
    f.venue.send({1, kCall, Side::Buy, 520, 5});
    f.venue.modify(1, 521, 3);
    REQUIRE(f.events.modified.size() == 1);
    CHECK(f.events.modified[0].price == 521);
    CHECK(f.events.modified[0].qty == 3);

    f.venue.modify(1, 521, 0);
    f.venue.modify(99, 521, 3);
    REQUIRE(f.events.rejected.size() == 2);
    CHECK(f.events.rejected[0].reason == RejectReason::InvalidQty);
    CHECK(f.events.rejected[1].reason == RejectReason::UnknownOrder);

    f.venue.cancel(1);
    CHECK(f.events.cancelled.back().cancelled_qty == 3);  // the modified qty
}

TEST_CASE("an IOC order with nothing to trade against is cancelled at once") {
    Fixture f;
    f.venue.send({1, kCall, Side::Buy, 520, 5, TimeInForce::IOC});
    CHECK(f.events.accepted.size() == 1);
    REQUIRE(f.events.cancelled.size() == 1);
    CHECK(f.events.cancelled[0].cancelled_qty == 5);
    CHECK_FALSE(f.venue.is_open(1));
}

TEST_CASE("subscribe is recorded") {
    Fixture f;
    f.venue.subscribe(kCall);
    CHECK(f.venue.is_subscribed(kCall));
}

TEST_CASE("sending without a listener is a programming error") {
    ManualClock clock;
    SimVenue venue{clock};
    venue.list_symbol(kCall);
    CHECK_THROWS_AS(venue.send({1, kCall, Side::Buy, 520, 5}), std::logic_error);
}

// ---- Trading through the order book ----------------------------------------------

namespace {
struct Market final : VenueListener {
    std::vector<OrderAccepted> accepted;
    std::vector<OrderRejected> rejected;
    std::vector<Fill> fills;
    std::vector<OrderCancelled> cancelled;
    std::vector<OrderModified> modified;
    std::vector<QuoteUpdate> quotes;
    std::vector<TradeUpdate> trades;

    void on_accepted(const OrderAccepted& e) override { accepted.push_back(e); }
    void on_rejected(const OrderRejected& e) override { rejected.push_back(e); }
    void on_fill(const Fill& e) override { fills.push_back(e); }
    void on_cancelled(const OrderCancelled& e) override { cancelled.push_back(e); }
    void on_modified(const OrderModified& e) override { modified.push_back(e); }
    void on_quote(const QuoteUpdate& e) override { quotes.push_back(e); }
    void on_trade(const TradeUpdate& e) override { trades.push_back(e); }
};

struct Exchange {
    ManualClock clock{Timestamp{100s}};
    SimVenue venue{clock};
    Market m;
    Exchange() {
        venue.list_symbol(kCall);
        venue.set_listener(&m);
        venue.subscribe(kCall);
    }
};
}  // namespace

TEST_CASE("a crossing order fills both sides at the resting price") {
    Exchange x;
    x.venue.send({1, kCall, Side::Sell, 530, 4});
    x.venue.send({2, kCall, Side::Buy, 535, 4});

    REQUIRE(x.m.fills.size() == 2);
    const Fill& taker = x.m.fills[0];
    const Fill& maker = x.m.fills[1];
    CHECK(taker.id == 2);
    CHECK(taker.side == Side::Buy);
    CHECK(taker.price == 530);
    CHECK(taker.leaves == 0);
    CHECK(maker.id == 1);
    CHECK(maker.side == Side::Sell);
    CHECK(maker.qty == 4);
    CHECK(maker.leaves == 0);
    CHECK(x.venue.open_order_count() == 0);

    REQUIRE(x.m.trades.size() == 1);
    CHECK(x.m.trades[0].price == 530);
}

TEST_CASE("quotes follow the top of the book") {
    Exchange x;
    REQUIRE(x.m.quotes.size() == 1);  // on subscribe: empty book
    CHECK(x.m.quotes[0].bid_qty == 0);
    CHECK(x.m.quotes[0].ask_qty == 0);

    x.venue.send({1, kCall, Side::Buy, 520, 3});
    x.venue.send({2, kCall, Side::Sell, 530, 5});
    const QuoteUpdate& q = x.m.quotes.back();
    CHECK(q.bid == 520);
    CHECK(q.bid_qty == 3);
    CHECK(q.ask == 530);
    CHECK(q.ask_qty == 5);

    x.venue.cancel(1);
    CHECK(x.m.quotes.back().bid_qty == 0);
}

TEST_CASE("a partial fill leaves the rest open, and cancel reports only that") {
    Exchange x;
    x.venue.send({1, kCall, Side::Sell, 530, 2});
    x.venue.send({2, kCall, Side::Buy, 530, 5});
    REQUIRE(x.m.fills.size() == 2);
    CHECK(x.m.fills[0].leaves == 3);
    CHECK(x.venue.is_open(2));
    CHECK_FALSE(x.venue.is_open(1));

    x.venue.cancel(2);
    REQUIRE(x.m.cancelled.size() == 1);
    CHECK(x.m.cancelled[0].cancelled_qty == 3);
}

TEST_CASE("an IOC order trades what it can and cancels the rest") {
    Exchange x;
    x.venue.send({1, kCall, Side::Sell, 530, 2});
    x.venue.send({2, kCall, Side::Buy, 530, 5, TimeInForce::IOC});
    REQUIRE(x.m.fills.size() == 2);
    REQUIRE(x.m.cancelled.size() == 1);
    CHECK(x.m.cancelled[0].id == 2);
    CHECK(x.m.cancelled[0].cancelled_qty == 3);
    CHECK_FALSE(x.venue.is_open(2));
    CHECK_FALSE(x.venue.book(kCall)->best_bid().has_value());
}

TEST_CASE("modify: reducing keeps priority, a new price loses it") {
    Exchange x;
    x.venue.send({1, kCall, Side::Buy, 520, 5});
    x.venue.send({2, kCall, Side::Buy, 520, 5});

    x.venue.modify(1, 520, 2);  // smaller, same price: still first
    x.venue.send({3, kCall, Side::Sell, 520, 1});
    REQUIRE(x.m.fills.size() == 2);
    CHECK(x.m.fills[1].id == 1);

    x.venue.modify(1, 519, 1);  // new price: back of the queue at 519
    x.venue.modify(1, 520, 1);  // and back to 520: now behind order 2
    x.venue.send({4, kCall, Side::Sell, 520, 1});
    CHECK(x.m.fills.back().id == 2);
}

TEST_CASE("modify to a crossing price trades at once") {
    Exchange x;
    x.venue.send({1, kCall, Side::Sell, 530, 2});
    x.venue.send({2, kCall, Side::Buy, 520, 2});
    CHECK(x.m.fills.empty());

    x.venue.modify(2, 530, 2);
    REQUIRE(x.m.modified.size() == 1);
    REQUIRE(x.m.fills.size() == 2);
    CHECK(x.m.fills[0].id == 2);
    CHECK(x.m.fills[0].price == 530);
    CHECK(x.venue.open_order_count() == 0);
}



// ---- Simulated traders (external orders) --------------------------------------------

TEST_CASE("an external order shows in the market but sends the client no order events") {
    Exchange x;
    REQUIRE(x.venue.submit_external({1, kCall, Side::Sell, 530, 5}));
    CHECK(x.m.accepted.empty());
    CHECK(x.m.fills.empty());
    CHECK(x.m.quotes.back().ask == 530);
    CHECK(x.m.quotes.back().ask_qty == 5);
    CHECK(x.venue.open_order_count() == 0);  // client's open orders only
}

TEST_CASE("the client can trade against simulated traders' orders") {
    Exchange x;
    REQUIRE(x.venue.submit_external({1, kCall, Side::Sell, 530, 5}));
    x.venue.send({1, kCall, Side::Buy, 530, 3});  // same number as the external id: no clash

    REQUIRE(x.m.fills.size() == 1);  // only the client's side
    CHECK(x.m.fills[0].id == 1);
    CHECK(x.m.fills[0].side == Side::Buy);
    CHECK(x.m.fills[0].qty == 3);
    CHECK(x.m.fills[0].leaves == 0);
    REQUIRE(x.m.trades.size() == 1);
    CHECK(x.m.quotes.back().ask_qty == 2);
}

TEST_CASE("an aggressive simulated trader fills the client's resting quote") {
    Exchange x;
    x.venue.send({7, kCall, Side::Buy, 520, 4});
    const auto r = x.venue.submit_external({100, kCall, Side::Sell, 515, 3, TimeInForce::IOC});
    REQUIRE(r);
    REQUIRE(r->executions.size() == 1);
    CHECK(r->executions[0].price == 520);  // the client's resting price

    REQUIRE(x.m.fills.size() == 1);
    CHECK(x.m.fills[0].id == 7);
    CHECK(x.m.fills[0].side == Side::Buy);
    CHECK(x.m.fills[0].qty == 3);
    CHECK(x.m.fills[0].leaves == 1);
    CHECK(x.venue.is_open(7));
    CHECK(x.m.cancelled.empty());  // the external IOC remainder is not the client's business

    x.venue.cancel(7);
    CHECK(x.m.cancelled.back().cancelled_qty == 1);
}

TEST_CASE("trades between simulated traders only show as market data") {
    Exchange x;
    REQUIRE(x.venue.submit_external({1, kCall, Side::Sell, 530, 2}));
    const auto r = x.venue.submit_external({2, kCall, Side::Buy, 530, 2});
    REQUIRE(r);
    CHECK(r->executions.size() == 1);
    CHECK(x.m.fills.empty());
    REQUIRE(x.m.trades.size() == 1);
    CHECK(x.m.trades[0].qty == 2);
}

TEST_CASE("cancel_external removes the order and updates the quote") {
    Exchange x;
    REQUIRE(x.venue.submit_external({1, kCall, Side::Buy, 520, 6}));
    const auto removed = x.venue.cancel_external(1, kCall);
    REQUIRE(removed);
    CHECK(*removed == 6);
    CHECK(x.m.quotes.back().bid_qty == 0);
    CHECK(x.m.cancelled.empty());
    CHECK(x.venue.cancel_external(1, kCall).error() == BookError::UnknownOrder);
}

TEST_CASE("client ids in the external range are rejected, unlisted external symbols throw") {
    Exchange x;
    x.venue.send({SimVenue::kExternalIdBit | 5, kCall, Side::Buy, 520, 1});
    REQUIRE(x.m.rejected.size() == 1);
    CHECK(x.m.rejected[0].reason == RejectReason::VenueError);
    CHECK_THROWS_AS((void)x.venue.submit_external({1, "NOT_LISTED", Side::Buy, 520, 1}), std::logic_error);
}