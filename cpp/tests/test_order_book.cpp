#include <doctest/doctest.h>

#include "mmsim/book/order_book.hpp"

using namespace mmsim;

TEST_CASE("an empty book has no prices and no orders") {
    OrderBook book;
    CHECK_FALSE(book.best_bid().has_value());
    CHECK_FALSE(book.best_ask().has_value());
    CHECK(book.order_count() == 0);
    CHECK(book.depth_at(Side::Buy, 520) == 0);
}

TEST_CASE("best bid is the highest bid, best ask the lowest ask") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Buy, 518, 5));
    REQUIRE(book.add(2, Side::Buy, 520, 3));
    REQUIRE(book.add(3, Side::Sell, 535, 2));
    REQUIRE(book.add(4, Side::Sell, 530, 4));

    CHECK(book.best_bid() == 520);
    CHECK(book.best_ask() == 530);
    CHECK(book.order_count() == 4);
    CHECK(book.level_count(Side::Buy) == 2);
    CHECK(book.level_count(Side::Sell) == 2);
}

TEST_CASE("orders at the same price add up in depth") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Buy, 520, 3));
    REQUIRE(book.add(2, Side::Buy, 520, 7));
    CHECK(book.depth_at(Side::Buy, 520) == 10);
    CHECK(book.level_count(Side::Buy) == 1);
    CHECK(book.depth_at(Side::Sell, 520) == 0);  // other side is separate
}

TEST_CASE("cancel returns the resting qty and reduces depth") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Buy, 520, 3));
    REQUIRE(book.add(2, Side::Buy, 520, 7));

    const auto removed = book.cancel(1);
    REQUIRE(removed.has_value());
    CHECK(*removed == 3);
    CHECK(book.depth_at(Side::Buy, 520) == 7);
    CHECK(book.order_count() == 1);
}

TEST_CASE("cancelling the last order at the best price moves the best price") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Buy, 520, 3));
    REQUIRE(book.add(2, Side::Buy, 518, 5));
    REQUIRE(book.add(3, Side::Sell, 530, 4));
    REQUIRE(book.add(4, Side::Sell, 532, 1));

    REQUIRE(book.cancel(1));
    CHECK(book.best_bid() == 518);
    CHECK(book.level_count(Side::Buy) == 1);  // the empty 520 level is gone

    REQUIRE(book.cancel(3));
    CHECK(book.best_ask() == 532);

    REQUIRE(book.cancel(2));
    REQUIRE(book.cancel(4));
    CHECK_FALSE(book.best_bid().has_value());
    CHECK_FALSE(book.best_ask().has_value());
    CHECK(book.order_count() == 0);
}

TEST_CASE("cancel in the middle of a queue keeps the others") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Sell, 530, 1));
    REQUIRE(book.add(2, Side::Sell, 530, 2));
    REQUIRE(book.add(3, Side::Sell, 530, 4));
    REQUIRE(book.cancel(2));
    CHECK(book.depth_at(Side::Sell, 530) == 5);
    CHECK(book.cancel(1).value() == 1);
    CHECK(book.cancel(3).value() == 4);
    CHECK(book.level_count(Side::Sell) == 0);
}

TEST_CASE("bad requests are rejected with the right error and change nothing") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Buy, 520, 3));

    CHECK(book.add(1, Side::Sell, 530, 2).error() == BookError::DuplicateId);
    CHECK(book.add(2, Side::Buy, 520, 0).error() == BookError::InvalidQty);
    CHECK(book.add(3, Side::Buy, 0, 5).error() == BookError::InvalidPrice);
    CHECK(book.cancel(99).error() == BookError::UnknownOrder);

    CHECK(book.order_count() == 1);
    CHECK(book.depth_at(Side::Buy, 520) == 3);
    CHECK_FALSE(book.best_ask().has_value());
}

TEST_CASE("an id can be reused after its order is cancelled") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Buy, 520, 3));
    REQUIRE(book.cancel(1));
    CHECK(book.add(1, Side::Sell, 530, 2).has_value());
    CHECK(book.best_ask() == 530);
}

TEST_CASE("a crossing order trades fully at the resting price") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Sell, 530, 4));
    const auto r = book.add(2, Side::Buy, 535, 4);  // willing to pay more than the ask
    REQUIRE(r);
    REQUIRE(r->executions.size() == 1);
    const Execution& e = r->executions[0];
    CHECK(e.taker == 2);
    CHECK(e.maker == 1);
    CHECK(e.price == 530);  // the maker's price, not the taker's limit
    CHECK(e.qty == 4);
    CHECK(e.taker_leaves == 0);
    CHECK(e.maker_leaves == 0);
    CHECK(r->rested == 0);
    CHECK(book.order_count() == 0);
    CHECK_FALSE(book.best_ask().has_value());
}

TEST_CASE("a partial fill rests the remainder on the other side") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Sell, 530, 3));
    const auto r = book.add(2, Side::Buy, 530, 5);
    REQUIRE(r);
    REQUIRE(r->executions.size() == 1);
    CHECK(r->executions[0].qty == 3);
    CHECK(r->rested == 2);
    CHECK(book.best_bid() == 530);
    CHECK(book.depth_at(Side::Buy, 530) == 2);
    CHECK_FALSE(book.best_ask().has_value());
}

TEST_CASE("an aggressive order sweeps several levels, best price first") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Sell, 532, 2));
    REQUIRE(book.add(2, Side::Sell, 530, 4));
    REQUIRE(book.add(3, Side::Sell, 535, 10));
    const auto r = book.add(4, Side::Buy, 532, 5);
    REQUIRE(r);
    REQUIRE(r->executions.size() == 2);
    CHECK(r->executions[0].price == 530);
    CHECK(r->executions[0].qty == 4);
    CHECK(r->executions[1].price == 532);
    CHECK(r->executions[1].qty == 1);
    CHECK(r->executions[1].maker_leaves == 1);
    CHECK(book.best_ask() == 532);  // 535 was beyond the limit and is untouched
    CHECK(book.depth_at(Side::Sell, 535) == 10);
}

TEST_CASE("at one price, the oldest order fills first") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Buy, 520, 2));
    REQUIRE(book.add(2, Side::Buy, 520, 2));
    REQUIRE(book.add(3, Side::Buy, 520, 2));
    const auto r = book.add(4, Side::Sell, 520, 3);
    REQUIRE(r);
    REQUIRE(r->executions.size() == 2);
    CHECK(r->executions[0].maker == 1);
    CHECK(r->executions[1].maker == 2);
    CHECK(book.resting_qty(1) == 0);
    CHECK(book.resting_qty(2) == 1);
    CHECK(book.resting_qty(3) == 2);
}

TEST_CASE("a non-crossing order does not trade") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Sell, 530, 4));
    const auto r = book.add(2, Side::Buy, 529, 4);
    REQUIRE(r);
    CHECK(r->executions.empty());
    CHECK(r->rested == 4);
    CHECK(book.best_bid() == 529);
    CHECK(book.best_ask() == 530);
}

TEST_CASE("without resting, the remainder is reported as unfilled (IOC)") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Sell, 530, 3));
    const auto r = book.add(2, Side::Buy, 530, 5, /*rest_remainder=*/false);
    REQUIRE(r);
    CHECK(r->executions.size() == 1);
    CHECK(r->rested == 0);
    CHECK(r->unfilled == 2);
    CHECK_FALSE(book.best_bid().has_value());
}

TEST_CASE("reduce keeps the place in the queue") {
    OrderBook book;
    REQUIRE(book.add(1, Side::Buy, 520, 5));
    REQUIRE(book.add(2, Side::Buy, 520, 5));
    REQUIRE(book.reduce(1, 2));
    CHECK(book.depth_at(Side::Buy, 520) == 7);
    const auto r = book.add(3, Side::Sell, 520, 1);
    REQUIRE(r);
    CHECK(r->executions[0].maker == 1);  // still first in line

    CHECK(book.reduce(1, 1).error() == BookError::InvalidQty);   // not a reduction
    CHECK(book.reduce(1, 0).error() == BookError::InvalidQty);
    CHECK(book.reduce(99, 1).error() == BookError::UnknownOrder);
}