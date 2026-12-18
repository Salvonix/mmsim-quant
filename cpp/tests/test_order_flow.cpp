#include <doctest/doctest.h>

#include <chrono>
#include <vector>

#include "mmsim/sim/fair_value.hpp"
#include "mmsim/sim/order_flow.hpp"
#include "mmsim/sim/sim_venue.hpp"

using namespace mmsim;
using namespace std::chrono_literals;

namespace {

const Symbol kOpt = "SPY261218C00600000";
const Timestamp kStart{1'000s};

struct Strategy final : VenueListener {
    std::vector<Fill> fills;
    std::vector<QuoteUpdate> quotes;
    std::vector<TradeUpdate> trades;
    void on_accepted(const OrderAccepted&) override {}
    void on_rejected(const OrderRejected&) override {}
    void on_fill(const Fill& e) override { fills.push_back(e); }
    void on_cancelled(const OrderCancelled&) override {}
    void on_modified(const OrderModified&) override {}
    void on_quote(const QuoteUpdate& e) override { quotes.push_back(e); }
    void on_trade(const TradeUpdate& e) override { trades.push_back(e); }
};

struct Session {
    ManualClock clock{kStart};
    SimVenue venue{clock};
    Strategy strategy;
    Session() {
        venue.list_symbol(kOpt);
        venue.set_listener(&strategy);
    }
};

OrderFlowConfig config(std::uint64_t seed = 42) {
    OrderFlowConfig c;
    c.symbol = kOpt;
    c.seed = seed;
    return c;
}

}  // namespace

TEST_CASE("random walk fair value: deterministic, one tick per step, never below the floor") {
    RandomWalkFairValue a{3, kStart, 1s, 7};
    RandomWalkFairValue b{3, kStart, 1s, 7};
    Price prev = 3;
    for (int i = 1; i <= 2000; ++i) {
        const Price va = a.fair_value(kStart + std::chrono::seconds{i});
        CHECK(va == b.fair_value(kStart + std::chrono::seconds{i}));
        CHECK(va >= 1);
        CHECK(va - prev <= 1);
        CHECK(prev - va <= 1);
        prev = va;
    }
    CHECK(a.fair_value(kStart) == prev);  // going back in time changes nothing
}

TEST_CASE("the same seed produces exactly the same market") {
    Session s1, s2;
    ConstantFairValue fv1{600}, fv2{600};
    OrderFlowGenerator g1{config(), s1.venue, fv1, kStart};
    OrderFlowGenerator g2{config(), s2.venue, fv2, kStart};
    g1.run_until(s1.clock, kStart + 600s);
    g2.run_until(s2.clock, kStart + 600s);

    CHECK(g1.stats().passive == g2.stats().passive);
    CHECK(g1.stats().aggressive == g2.stats().aggressive);
    CHECK(g1.stats().cancels == g2.stats().cancels);
    CHECK(g1.stats().executions == g2.stats().executions);
    const OrderBook& b1 = *s1.venue.book(kOpt);
    const OrderBook& b2 = *s2.venue.book(kOpt);
    CHECK(b1.best_bid() == b2.best_bid());
    CHECK(b1.best_ask() == b2.best_ask());
    CHECK(b1.order_count() == b2.order_count());
}

TEST_CASE("event rates follow the configuration") {
    Session s;
    ConstantFairValue fv{600};
    OrderFlowGenerator g{config(), s.venue, fv, kStart};
    g.run_until(s.clock, kStart + 2000s);  // expect about 10,000 events at 5 per second

    const auto& st = g.stats();
    const double events = static_cast<double>(st.passive + st.aggressive + st.cancels);
    CHECK(events == doctest::Approx(10'000).epsilon(0.05));
    const double orders = static_cast<double>(st.passive + st.aggressive);
    CHECK(static_cast<double>(st.aggressive) / orders == doctest::Approx(0.2).epsilon(0.15));
    CHECK(st.executions > 0);
    CHECK(s.clock.now() == kStart + 2000s);
}

TEST_CASE("resting liquidity sits within the passive band around fair value") {
    Session s;
    ConstantFairValue fv{600};
    OrderFlowGenerator g{config(), s.venue, fv, kStart};
    g.run_until(s.clock, kStart + 600s);

    const OrderBook& book = *s.venue.book(kOpt);
    REQUIRE(book.best_bid().has_value());
    REQUIRE(book.best_ask().has_value());
    CHECK(*book.best_bid() < *book.best_ask());
    CHECK(*book.best_bid() <= 599);  // passive buys rest 1 to 5 ticks below 600
    CHECK(*book.best_ask() >= 601);  // passive sells 1 to 5 ticks above
    Qty outside = 0;
    for (Price p = 500; p <= 700; ++p) {
        if (p < 595 || p > 605) outside += book.depth_at(Side::Buy, p) + book.depth_at(Side::Sell, p);
    }
    CHECK(outside == 0);
}

TEST_CASE("the strategy sees the simulated market but gets no fills it did not earn") {
    Session s;
    s.venue.subscribe(kOpt);
    ConstantFairValue fv{600};
    OrderFlowGenerator g{config(), s.venue, fv, kStart};
    g.run_until(s.clock, kStart + 60s);

    CHECK(s.strategy.quotes.size() > 10);
    CHECK_FALSE(s.strategy.trades.empty());
    CHECK(s.strategy.fills.empty());  // it has no orders yet
}

TEST_CASE("a strategy quote at the top of the book gets filled by the simulated flow") {
    Session s;
    ConstantFairValue fv{600};
    OrderFlowGenerator g{config(), s.venue, fv, kStart};
    g.run_until(s.clock, kStart + 60s);  // let the book fill up first

    // Bid at fair value: above every passive bid (599 and lower), so first in line.
    s.venue.send({1, kOpt, Side::Buy, 600, 5});
    g.run_until(s.clock, kStart + 600s);

    REQUIRE_FALSE(s.strategy.fills.empty());
    for (const Fill& f : s.strategy.fills) {
        CHECK(f.id == 1);
        CHECK(f.side == Side::Buy);
        CHECK(f.price == 600);  // filled at its own resting price
        CHECK(f.ts > kStart + 60s);
    }
    CHECK(s.strategy.fills.back().leaves == 0);
}

TEST_CASE("a moving fair value drags the market with it") {
    Session s;
    RandomWalkFairValue fv{600, kStart, 1s, 3};
    OrderFlowGenerator g{config(), s.venue, fv, kStart};
    g.run_until(s.clock, kStart + 1800s);

    const Price now = fv.fair_value(s.clock.now());
    const OrderBook& book = *s.venue.book(kOpt);
    REQUIRE(book.best_bid().has_value());
    REQUIRE(book.best_ask().has_value());
    CHECK(*book.best_bid() < *book.best_ask());
    const Price mid2 = *book.best_bid() + *book.best_ask();  // twice the mid price
    CHECK(mid2 / 2 >= now - 15);  // stale orders lag a moving price a little
    CHECK(mid2 / 2 <= now + 15);
}

TEST_CASE("bad configurations are refused") {
    Session s;
    ConstantFairValue fv{600};
    auto c = config();
    c.events_per_second = 0;
    CHECK_THROWS_AS(OrderFlowGenerator(c, s.venue, fv, kStart), std::invalid_argument);
    c = config();
    c.symbol = "NOT_LISTED";
    CHECK_THROWS_AS(OrderFlowGenerator(c, s.venue, fv, kStart), std::invalid_argument);
    c = config();
    c.max_qty = 0;
    CHECK_THROWS_AS(OrderFlowGenerator(c, s.venue, fv, kStart), std::invalid_argument);
}