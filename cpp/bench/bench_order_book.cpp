// Order book latency: how long each operation takes, at several book sizes.
//
// The book is filled first with `resting` orders spread over 50 price levels a side, around
// a price of 100.00 (10000 ticks): the state a busy option book is in. Random numbers are
// drawn before timing starts, so only the book's own work is measured.
//
//   Add      a passive order (joins a queue, trades with nothing)
//   Cancel   one resting order, picked at random
//   Reduce   lowers a resting order's quantity in place (keeps its queue position)
//   Match    an order that trades with the one order at the best price
//   Sweep    an order that trades through `levels` price levels at once
//   Mixed    a realistic stream: 50% adds, 25% cancels, 15% aggressive, 10% reduces

#include <benchmark/benchmark.h>

#include <algorithm>
#include <cstdint>
#include <random>
#include <vector>

#include "mmsim/book/order_book.hpp"

using mmsim::OrderBook;
using mmsim::OrderId;
using mmsim::Price;
using mmsim::Qty;
using mmsim::Side;

namespace {

constexpr Price kMid = 10000;
constexpr Price kLevels = 50;     // price levels used on each side
constexpr std::size_t kBatch = 1024;  // operations per timed batch

// A passive order's side and price: bids below the mid, asks above, never crossing.
struct Passive {
    Side side;
    Price price;
};

std::vector<Passive> passive_orders(std::size_t n, std::uint64_t seed) {
    std::mt19937_64 rng{seed};
    std::uniform_int_distribution<Price> level(1, kLevels);
    std::bernoulli_distribution buy(0.5);
    std::vector<Passive> out(n);
    for (auto& p : out) {
        p.side = buy(rng) ? Side::Buy : Side::Sell;
        p.price = p.side == Side::Buy ? kMid - level(rng) : kMid + level(rng);
    }
    return out;
}

// A book with `n` resting orders, ids 1..n.
void fill(OrderBook& book, std::size_t n) {
    const auto orders = passive_orders(n, 42);
    for (std::size_t i = 0; i < n; ++i) (void)book.add(i + 1, orders[i].side, orders[i].price, 10);
}

void BM_Add(benchmark::State& state) {
    OrderBook book;
    const auto resting = static_cast<std::size_t>(state.range(0));
    fill(book, resting);
    const auto orders = passive_orders(kBatch, 7);
    OrderId id = resting + 1;
    for (auto _ : state) {
        const OrderId first = id;
        for (const Passive& p : orders) benchmark::DoNotOptimize(book.add(id++, p.side, p.price, 10));
        state.PauseTiming();  // put the book back to its size, untimed
        for (OrderId i = first; i < id; ++i) (void)book.cancel(i);
        state.ResumeTiming();
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * kBatch));
}

void BM_Cancel(benchmark::State& state) {
    OrderBook book;
    const auto resting = static_cast<std::size_t>(state.range(0));
    fill(book, resting);
    const auto orders = passive_orders(kBatch, 7);
    // Cancel the batch in a shuffled order, so cancels hit all over the book's queues.
    std::vector<std::size_t> order(kBatch);
    for (std::size_t i = 0; i < kBatch; ++i) order[i] = i;
    std::shuffle(order.begin(), order.end(), std::mt19937_64{3});
    OrderId base = resting + 1;
    for (auto _ : state) {
        state.PauseTiming();
        for (std::size_t i = 0; i < kBatch; ++i) (void)book.add(base + i, orders[i].side, orders[i].price, 10);
        state.ResumeTiming();
        for (std::size_t i : order) benchmark::DoNotOptimize(book.cancel(base + i));
        base += kBatch;
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * kBatch));
}

void BM_Reduce(benchmark::State& state) {
    OrderBook book;
    const auto resting = static_cast<std::size_t>(state.range(0));
    // Large orders, so they can be reduced many times before reaching 1.
    const auto orders = passive_orders(resting, 42);
    for (std::size_t i = 0; i < resting; ++i) (void)book.add(i + 1, orders[i].side, orders[i].price, 1'000'000);
    std::vector<OrderId> targets(kBatch);
    std::mt19937_64 rng{5};
    std::uniform_int_distribution<OrderId> pick(1, resting);
    for (auto& t : targets) t = pick(rng);
    Qty qty = 999'999;
    for (auto _ : state) {
        for (OrderId t : targets) benchmark::DoNotOptimize(book.reduce(t, qty));
        state.PauseTiming();
        if (--qty < 10) state.SkipWithError("ran out of quantity to reduce");
        state.ResumeTiming();
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * kBatch));
}

// One resting order at a better price than everything else, then an order that takes it:
// the pair is one add + one match of a single execution.
void BM_Match(benchmark::State& state) {
    OrderBook book;
    const auto resting = static_cast<std::size_t>(state.range(0));
    fill(book, resting);
    OrderId id = resting + 1;
    for (auto _ : state) {
        (void)book.add(id++, Side::Sell, kMid, 10);  // the new best ask, alone at its price
        benchmark::DoNotOptimize(book.add(id++, Side::Buy, kMid, 10, false));  // IOC: takes it
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations()));
    state.SetLabel("add + match, 1 execution");
}

// `levels` asks at consecutive prices, then one buy that trades through all of them.
void BM_Sweep(benchmark::State& state) {
    OrderBook book;
    fill(book, 10'000);
    const auto levels = static_cast<Price>(state.range(0));
    OrderId id = 1'000'000;
    for (auto _ : state) {
        for (Price p = 0; p < levels; ++p) (void)book.add(id++, Side::Sell, kMid - kLevels + p, 10);
        // Below the existing asks (which start at 10001), so only the new ones trade.
        benchmark::DoNotOptimize(book.add(id++, Side::Buy, kMid - kLevels + levels - 1, 10 * levels, false));
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * levels));
    state.SetLabel("adds the levels, then sweeps them; items = executions");
}

// A realistic mix at a steady book size: what a book does all day.
void BM_Mixed(benchmark::State& state) {
    OrderBook book;
    const auto resting = static_cast<std::size_t>(state.range(0));
    fill(book, resting);
    std::vector<OrderId> live(resting);
    for (std::size_t i = 0; i < resting; ++i) live[i] = i + 1;

    // Random numbers drawn up front.
    constexpr std::size_t kDraws = 1 << 16;
    std::mt19937_64 rng{11};
    std::vector<std::uint32_t> r(kDraws);
    for (auto& x : r) x = static_cast<std::uint32_t>(rng());
    std::size_t k = 0;
    auto next = [&]() { return r[k++ & (kDraws - 1)]; };

    OrderId id = resting + 1;
    for (auto _ : state) {
        const std::uint32_t kind = next() % 100;
        if (kind < 50 || live.empty()) {  // passive add
            const Side side = next() & 1 ? Side::Buy : Side::Sell;
            const Price offset = 1 + static_cast<Price>(next() % kLevels);
            const auto res = book.add(id, side, side == Side::Buy ? kMid - offset : kMid + offset, 10);
            if (res && res->rested > 0) live.push_back(id);
            ++id;
        } else if (kind < 75) {  // cancel a random live order (it may have been filled since)
            const std::size_t i = next() % live.size();
            benchmark::DoNotOptimize(book.cancel(live[i]));
            live[i] = live.back();
            live.pop_back();
        } else if (kind < 90) {  // aggressive IOC: up to 3 levels through
            const Side side = next() & 1 ? Side::Buy : Side::Sell;
            const Price reach = 1 + static_cast<Price>(next() % 3);
            benchmark::DoNotOptimize(book.add(id++, side, side == Side::Buy ? kMid + reach : kMid - reach,
                                              5 + static_cast<Qty>(next() % 20), false));
        } else {  // reduce a random live order
            const OrderId target = live[next() % live.size()];
            const Qty q = book.resting_qty(target);
            if (q > 1) benchmark::DoNotOptimize(book.reduce(target, q - 1));
        }
        // Keep the book near its size: refill from the far levels if it shrank a lot.
        if (book.order_count() < resting / 2) {
            state.PauseTiming();
            const auto refill = passive_orders(resting / 2, id);
            for (const Passive& p : refill) {
                if (book.add(id, p.side, p.price, 10)) live.push_back(id);
                ++id;
            }
            state.ResumeTiming();
        }
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations()));
    state.SetLabel("items = operations");
}

}  // namespace

BENCHMARK(BM_Add)->Arg(100)->Arg(10'000)->Arg(100'000);
BENCHMARK(BM_Cancel)->Arg(100)->Arg(10'000)->Arg(100'000);
BENCHMARK(BM_Reduce)->Arg(10'000);
BENCHMARK(BM_Match)->Arg(100)->Arg(10'000)->Arg(100'000);
BENCHMARK(BM_Sweep)->Arg(1)->Arg(5)->Arg(20);
BENCHMARK(BM_Mixed)->Arg(1'000)->Arg(10'000)->Arg(100'000);
