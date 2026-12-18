// Randomized differential test: OrderBook against ReferenceBook.
//
// Thousands of random operations go to both books. After every one, the results and
// the whole visible state must be identical. A failure prints the seed and the step,
// so the exact sequence can be replayed.

#include <doctest/doctest.h>

#include <cstdint>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "mmsim/book/order_book.hpp"
#include "reference_book.hpp"

using namespace mmsim;
using mmsim::testing::ReferenceBook;

namespace {

constexpr Price kMinPrice = 95;   // a narrow band, so orders cross often
constexpr Price kMaxPrice = 105;  // and queues at one price get long
constexpr int kSeeds = 20;
constexpr int kStepsPerSeed = 5000;

std::string describe(const Execution& e) {
    std::ostringstream s;
    s << "{taker " << e.taker << " maker " << e.maker << " px " << e.price << " qty " << e.qty
      << " taker_leaves " << e.taker_leaves << " maker_leaves " << e.maker_leaves << "}";
    return s.str();
}

bool same(const Execution& a, const Execution& b) {
    return a.taker == b.taker && a.maker == b.maker && a.taker_side == b.taker_side && a.price == b.price &&
           a.qty == b.qty && a.taker_leaves == b.taker_leaves && a.maker_leaves == b.maker_leaves;
}

// Empty if both add() results agree, otherwise a description of the first difference.
std::string compare(const std::expected<AddResult, BookError>& fast,
                    const std::expected<AddResult, BookError>& ref) {
    if (fast.has_value() != ref.has_value()) return "one add succeeded, the other failed";
    if (!fast) return fast.error() == ref.error() ? "" : "different add errors";
    if (fast->executions.size() != ref->executions.size()) {
        return "execution count " + std::to_string(fast->executions.size()) + " vs " +
               std::to_string(ref->executions.size());
    }
    for (std::size_t i = 0; i < fast->executions.size(); ++i) {
        if (!same(fast->executions[i], ref->executions[i])) {
            return "execution " + std::to_string(i) + ": " + describe(fast->executions[i]) + " vs " +
                   describe(ref->executions[i]);
        }
    }
    if (fast->rested != ref->rested) return "rested qty differs";
    if (fast->unfilled != ref->unfilled) return "unfilled qty differs";
    return "";
}

// Empty if both books show the same state, otherwise the first difference.
// Checking every order id is the slow part, so callers do it only now and then.
std::string compare(const OrderBook& fast, const ReferenceBook& ref, OrderId max_id, bool every_order) {
    if (fast.best_bid() != ref.best_bid()) return "best bid differs";
    if (fast.best_ask() != ref.best_ask()) return "best ask differs";
    if (fast.best_bid() && fast.best_ask() && *fast.best_bid() >= *fast.best_ask()) return "book is crossed";
    if (fast.order_count() != ref.order_count()) return "order count differs";
    for (Price p = kMinPrice; p <= kMaxPrice; ++p) {
        for (const Side side : {Side::Buy, Side::Sell}) {
            if (fast.depth_at(side, p) != ref.depth_at(side, p)) return "depth differs at " + std::to_string(p);
        }
    }
    if (!every_order) return "";
    for (OrderId id = 1; id <= max_id; ++id) {
        if (fast.resting_qty(id) != ref.resting_qty(id)) return "resting qty differs for order " + std::to_string(id);
    }
    return "";
}

}  // namespace

TEST_CASE("OrderBook matches the reference book on random operations") {
    for (int seed = 1; seed <= kSeeds; ++seed) {
        std::mt19937_64 rng(static_cast<std::uint64_t>(seed));
        auto uniform = [&rng](std::int64_t lo, std::int64_t hi) {
            return std::uniform_int_distribution<std::int64_t>(lo, hi)(rng);
        };

        OrderBook fast;
        ReferenceBook ref;
        OrderId next_id = 1;
        std::vector<OrderId> ids;  // every id used so far; some still rest, some are gone

        for (int step = 0; step < kStepsPerSeed; ++step) {
            CAPTURE(seed);
            CAPTURE(step);
            std::string diff;
            const auto roll = uniform(0, 99);

            if (roll < 55 || ids.empty()) {  // add a new order
                const OrderId id = next_id++;
                ids.push_back(id);
                const Side side = uniform(0, 1) == 0 ? Side::Buy : Side::Sell;
                const Price price = uniform(kMinPrice, kMaxPrice);
                const Qty qty = uniform(1, 10);
                const bool rest = uniform(0, 99) >= 15;  // 15% IOC
                diff = compare(fast.add(id, side, price, qty, rest), ref.add(id, side, price, qty, rest));
            } else if (roll < 80) {  // cancel: usually a known id, sometimes an unknown one
                const OrderId id = uniform(0, 9) == 0 ? next_id + 1000 : ids[uniform(0, ids.size() - 1)];
                const auto a = fast.cancel(id);
                const auto b = ref.cancel(id);
                if (a.has_value() != b.has_value() || (a && *a != *b) || (!a && a.error() != b.error())) {
                    diff = "cancel results differ";
                }
            } else if (roll < 95) {  // reduce: valid and invalid quantities
                const OrderId id = ids[uniform(0, ids.size() - 1)];
                const Qty new_qty = uniform(0, 10);
                const auto a = fast.reduce(id, new_qty);
                const auto b = ref.reduce(id, new_qty);
                if (a.has_value() != b.has_value() || (!a && a.error() != b.error())) diff = "reduce results differ";
            } else {  // add with an id that was used before (rejected if still resting)
                const OrderId id = ids[uniform(0, ids.size() - 1)];
                const Side side = uniform(0, 1) == 0 ? Side::Buy : Side::Sell;
                const Price price = uniform(kMinPrice, kMaxPrice);
                const Qty qty = uniform(1, 10);
                diff = compare(fast.add(id, side, price, qty), ref.add(id, side, price, qty));
            }

            if (diff.empty()) diff = compare(fast, ref, next_id, step % 100 == 0 || step == kStepsPerSeed - 1);
            REQUIRE_MESSAGE(diff.empty(), diff);
        }
    }
}