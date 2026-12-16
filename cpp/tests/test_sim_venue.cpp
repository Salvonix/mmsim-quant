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