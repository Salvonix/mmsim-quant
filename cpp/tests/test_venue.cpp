#include <doctest/doctest.h>

#include <chrono>
#include <vector>

#include "mmsim/venue/clock.hpp"
#include "mmsim/venue/venue.hpp"

using namespace mmsim;
using namespace std::chrono_literals;

namespace {

// Records every event it receives, like a strategy would react to them.
struct RecordingListener final : VenueListener {
    std::vector<OrderAccepted> accepted;
    std::vector<OrderRejected> rejected;
    std::vector<Fill> fills;
    std::vector<OrderCancelled> cancelled;
    std::vector<OrderModified> modified;
    std::vector<QuoteUpdate> quotes;

    void on_accepted(const OrderAccepted& e) override { accepted.push_back(e); }
    void on_rejected(const OrderRejected& e) override { rejected.push_back(e); }
    void on_fill(const Fill& e) override { fills.push_back(e); }
    void on_cancelled(const OrderCancelled& e) override { cancelled.push_back(e); }
    void on_modified(const OrderModified& e) override { modified.push_back(e); }
    void on_quote(const QuoteUpdate& e) override { quotes.push_back(e); }
};

// The smallest possible venue: accepts valid orders and fills them in full at once.
// It only exists to check the contract; SimVenue and MoomooVenue will be the real ones.
class FillEverythingVenue final : public Venue {
public:
    explicit FillEverythingVenue(const Clock& clock) : clock_(clock) {}

    void set_listener(VenueListener* l) override { listener_ = l; }

    void send(const NewOrder& o) override {
        if (o.qty <= 0) {
            listener_->on_rejected({o.id, RejectReason::InvalidQty, "qty must be positive", clock_.now()});
            return;
        }
        listener_->on_accepted({o.id, clock_.now()});
        listener_->on_fill({o.id, o.symbol, o.side, o.price, o.qty, 0, clock_.now()});
    }
    void cancel(ClientOrderId id) override {
        listener_->on_rejected({id, RejectReason::UnknownOrder, "already filled", clock_.now()});
    }
    void modify(ClientOrderId id, Price, Qty) override {
        listener_->on_rejected({id, RejectReason::UnknownOrder, "already filled", clock_.now()});
    }
    void subscribe(const Symbol& s) override {
        listener_->on_quote({s, 520, 10, 530, 10, clock_.now()});
    }

private:
    const Clock& clock_;
    VenueListener* listener_ = nullptr;
};

}  // namespace

TEST_CASE("a strategy sees outcomes as events, never as return values") {
    ManualClock clock{Timestamp{1'000s}};
    FillEverythingVenue venue{clock};
    RecordingListener events;
    Venue& v = venue;  // the strategy only knows the interface
    v.set_listener(&events);

    const Symbol spy_call = "SPY261218C00600000";
    v.send({1, spy_call, Side::Buy, 525, 3});
    REQUIRE(events.accepted.size() == 1);
    REQUIRE(events.fills.size() == 1);
    CHECK(events.fills[0].price == 525);
    CHECK(events.fills[0].qty == 3);
    CHECK(events.fills[0].leaves == 0);
    CHECK(events.fills[0].ts == Timestamp{1'000s});

    v.send({2, spy_call, Side::Sell, 530, 0});
    REQUIRE(events.rejected.size() == 1);
    CHECK(events.rejected[0].reason == RejectReason::InvalidQty);

    v.cancel(1);
    CHECK(events.rejected.back().reason == RejectReason::UnknownOrder);

    v.subscribe(spy_call);
    REQUIRE(events.quotes.size() == 1);
    CHECK(events.quotes[0].bid < events.quotes[0].ask);
}

TEST_CASE("manual clock moves only when told to") {
    ManualClock clock;
    CHECK(clock.now() == Timestamp{});
    clock.advance(250ms);
    CHECK(clock.now() == Timestamp{250ms});
    clock.set(Timestamp{5s});
    CHECK(clock.now() == Timestamp{5s});
}

TEST_CASE("prices are integer ticks") {
    static_assert(kTicksPerDollar == 100);
    const Price five_twenty_five = 525;  // $5.25
    CHECK(five_twenty_five / kTicksPerDollar == 5);
    CHECK(five_twenty_five % kTicksPerDollar == 25);
}