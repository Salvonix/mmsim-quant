#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <stdexcept>

#include "mmsim/backtest/backtest.hpp"
#include "mmsim/sim/sim_venue.hpp"
#include "mmsim/strategy/simple_market_maker.hpp"

using namespace mmsim;
using namespace std::chrono_literals;

namespace {

const Symbol kOpt = "SPY261218C00600000";
const Timestamp kT0{1'000s};

// A theoretical value the test can move by hand.
struct SettableValue final : FairValueModel {
    Price value = 500;
    Price fair_value(Timestamp) override { return value; }
};

struct Desk {
    ManualClock clock{kT0};
    SimVenue venue{clock};
    SettableValue theo;
    SimpleMarketMaker mm;

    explicit Desk(MarketMakerConfig c = {}) : mm{with_symbol(c), venue, theo} {
        venue.list_symbol(kOpt);
        venue.set_listener(&mm);
    }
    static MarketMakerConfig with_symbol(MarketMakerConfig c) {
        c.symbol = kOpt;
        return c;
    }
    // A simulated trader hits our bid (sells) or lifts our ask (buys).
    void hit(Side side, Price limit, Qty qty, ClientOrderId id) {
        REQUIRE(venue.submit_external({id, kOpt, side, limit, qty, TimeInForce::IOC}));
    }
};

}  // namespace

TEST_CASE("quotes a bid and an ask around theo") {
    Desk d;
    d.mm.decide(kT0);
    CHECK(d.mm.bid_price() == 498);
    CHECK(d.mm.ask_price() == 502);
    const OrderBook& book = *d.venue.book(kOpt);
    CHECK(book.depth_at(Side::Buy, 498) == 5);
    CHECK(book.depth_at(Side::Sell, 502) == 5);
    CHECK(d.mm.stats().orders_sent == 2);

    d.mm.decide(kT0 + 1s);  // nothing changed: nothing to do
    CHECK(d.mm.stats().orders_sent == 2);
    CHECK(d.mm.stats().modifies == 0);
}

TEST_CASE("quotes follow theo when it moves") {
    Desk d;
    d.mm.decide(kT0);
    d.theo.value = 510;
    d.mm.decide(kT0 + 1s);
    CHECK(d.mm.bid_price() == 508);
    CHECK(d.mm.ask_price() == 512);
    CHECK(d.mm.stats().modifies == 2);
    const OrderBook& book = *d.venue.book(kOpt);
    CHECK(book.depth_at(Side::Buy, 498) == 0);
    CHECK(book.depth_at(Side::Buy, 508) == 5);
}

TEST_CASE("a jump in theo larger than the spread does not make it trade with itself") {
    Desk d;
    d.mm.decide(kT0);
    d.theo.value = 520;  // up 20 ticks: the new bid (518) is far above the old ask (502)
    d.mm.decide(kT0 + 1s);
    CHECK(d.mm.stats().fills == 0);
    CHECK(d.mm.position() == 0);
    CHECK(d.mm.bid_price() == 518);
    CHECK(d.mm.ask_price() == 522);

    d.theo.value = 480;  // and down 40
    d.mm.decide(kT0 + 2s);
    CHECK(d.mm.stats().fills == 0);
    CHECK(d.mm.bid_price() == 478);
    CHECK(d.mm.ask_price() == 482);
}

TEST_CASE("fills update position, cash and edge") {
    Desk d;
    d.mm.decide(kT0);
    d.hit(Side::Sell, 1, 3, 100);  // someone sells 3 into our 498 bid
    CHECK(d.mm.position() == 3);
    CHECK(d.mm.cash() == -3 * 498);
    CHECK(d.mm.edge() == 3 * 2);  // bought 2 ticks under theo
    CHECK(d.mm.pnl(500) == 6);

    d.hit(Side::Buy, 1000, 5, 101);  // someone buys 5 from our 502 ask
    CHECK(d.mm.position() == -2);
    CHECK(d.mm.cash() == -3 * 498 + 5 * 502);
    CHECK(d.mm.edge() == 3 * 2 + 5 * 2);
    CHECK(d.mm.stats().fills == 2);
    CHECK(d.mm.stats().volume == 8);
    CHECK_FALSE(d.mm.ask_price().has_value());  // fully filled: no ask until the next decide

    d.mm.decide(kT0 + 1s);
    CHECK(d.mm.ask_price() == 502);  // re-quoted
}

TEST_CASE("inventory P&L appears when theo moves against the position") {
    Desk d;
    d.mm.decide(kT0);
    d.hit(Side::Sell, 1, 5, 100);  // long 5 at 498
    d.theo.value = 490;            // the market drops 10 ticks
    const auto total = d.mm.pnl(490);
    CHECK(total == 5 * (490 - 498));
    CHECK(d.mm.edge() == 10);
    CHECK(total - d.mm.edge() == -50);  // inventory P&L: 5 contracts x -10 ticks
}

TEST_CASE("the position limit stops quoting on the side that would grow it") {
    MarketMakerConfig c;
    c.max_position = 5;
    Desk d{c};
    d.mm.decide(kT0);
    d.hit(Side::Sell, 1, 5, 100);  // long 5: at the limit
    d.mm.decide(kT0 + 1s);
    CHECK_FALSE(d.mm.bid_price().has_value());
    CHECK(d.mm.ask_price() == 502);  // still happy to sell down
    CHECK(d.venue.book(kOpt)->depth_at(Side::Buy, 498) == 0);

    d.hit(Side::Buy, 1000, 2, 101);  // sold 2: back under the limit
    d.mm.decide(kT0 + 2s);
    CHECK(d.mm.bid_price() == 498);
}

TEST_CASE("a session with a constant fair value earns only spread") {
    BacktestConfig c;
    c.fair_source = FairValueSource::Constant;
    c.duration = 60min;
    const BacktestResult r = run_backtest(c);
    CHECK(r.mm.fills > 0);
    CHECK(r.edge_pnl > 0);
    CHECK(r.inventory_pnl == 0);  // theo never moved, so holding inventory cost nothing
    CHECK(r.total_pnl == r.edge_pnl);
    CHECK(std::abs(r.final_position) <= c.mm.max_position);
}

TEST_CASE("a session with a moving fair value: P&L splits into edge and inventory") {
    BacktestConfig c;
    c.duration = 60min;
    const BacktestResult r = run_backtest(c);
    CHECK(r.mm.fills > 0);
    CHECK(r.edge_pnl > 0);
    CHECK(r.total_pnl == r.edge_pnl + r.inventory_pnl);
    CHECK(r.total_pnl == r.cash + r.final_position * r.final_theo);
    CHECK(r.mm.max_abs_position <= c.mm.max_position + c.mm.quote_qty);
}

TEST_CASE("the same config gives the same session") {
    BacktestConfig c;
    c.duration = 30min;
    const BacktestResult a = run_backtest(c);
    const BacktestResult b = run_backtest(c);
    CHECK(a.total_pnl == b.total_pnl);
    CHECK(a.mm.fills == b.mm.fills);
    CHECK(a.final_position == b.final_position);
}

// --- Inventory skew

TEST_CASE("with skew, a long position moves both quotes down") {
    MarketMakerConfig c;
    c.skew_per_contract = 0.1;
    Desk d{c};
    d.mm.decide(kT0);
    CHECK(d.mm.bid_price() == 498);  // flat: centred on theo as before
    for (ClientOrderId i = 1; i <= 4; ++i) {
        d.hit(Side::Sell, 1, 5, 900 + i);  // a trader sells 5 into our bid, four times
        d.mm.decide(kT0 + std::chrono::seconds{i});
    }
    CHECK(d.mm.position() == 20);
    // Long 20 x 0.1 = 2 ticks: centre 498, so bid 496 and ask 500.
    CHECK(d.mm.quote_centre(500) == 498);
    CHECK(d.mm.bid_price() == 496);
    CHECK(d.mm.ask_price() == 500);
}

TEST_CASE("with skew, a short position moves both quotes up") {
    MarketMakerConfig c;
    c.skew_per_contract = 0.25;
    Desk d{c};
    d.mm.decide(kT0);
    for (ClientOrderId i = 1; i <= 2; ++i) {
        d.hit(Side::Buy, 10'000, 5, 900 + i);  // a trader buys 5 from our ask, twice
        d.mm.decide(kT0 + std::chrono::seconds{i});
    }
    CHECK(d.mm.position() == -10);
    // Short 10 x 0.25 = 2.5 ticks, rounded away from zero: 3. Centre 503.
    CHECK(d.mm.quote_centre(500) == 503);
    CHECK(d.mm.bid_price() == 501);
    CHECK(d.mm.ask_price() == 505);
}

TEST_CASE("negative skew is rejected") {
    MarketMakerConfig c;
    c.skew_per_contract = -0.1;
    c.symbol = kOpt;
    ManualClock clock{kT0};
    SimVenue venue{clock};
    SettableValue theo;
    CHECK_THROWS_AS(SimpleMarketMaker(c, venue, theo), std::invalid_argument);
}

TEST_CASE("mean |position| is averaged over decisions") {
    Desk d;
    d.mm.decide(kT0);                    // |position| 0
    d.hit(Side::Sell, 1, 5, 901);
    d.mm.decide(kT0 + 1s);               // |position| 5
    CHECK(d.mm.stats().decisions == 2);
    CHECK(d.mm.stats().mean_abs_position() == doctest::Approx(2.5));
}

TEST_CASE("skew makes the market maker hold less inventory over a session") {
    double plain = 0.0, skewed = 0.0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        BacktestConfig c;
        c.fair_seed = seed;
        c.flow.seed = seed;
        c.duration = 60min;
        plain += run_backtest(c).mm.mean_abs_position();
        c.mm.skew_per_contract = 0.1;
        skewed += run_backtest(c).mm.mean_abs_position();
    }
    MESSAGE("mean |position| without skew " << plain / 4 << ", with skew " << skewed / 4);
    CHECK(skewed < 0.7 * plain);
}