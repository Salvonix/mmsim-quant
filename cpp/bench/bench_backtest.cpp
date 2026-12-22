// Whole-session speed: how long one simulated 6h30 trading day takes, and how many market
// events per second the simulator gets through (orders, cancels and the market maker's
// reaction to each, all through the venue and the order book).

#include <benchmark/benchmark.h>

#include <cstdint>

#include "mmsim/backtest/backtest.hpp"

namespace {

void run(benchmark::State& state, mmsim::BacktestConfig config) {
    std::size_t events = 0;
    for (auto _ : state) {
        const mmsim::BacktestResult r = mmsim::run_backtest(config);
        events = r.flow.passive + r.flow.aggressive + r.flow.cancels;
        std::int64_t pnl = r.total_pnl;
        benchmark::DoNotOptimize(pnl);
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * events));
    state.counters["events"] = static_cast<double>(events);
}

void BM_SessionRandomWalk(benchmark::State& state) {
    run(state, mmsim::BacktestConfig{});
}

#ifdef MMSIM_WITH_OPTLIB
void BM_SessionOptlibHedged(benchmark::State& state) {
    mmsim::BacktestConfig c;
    c.fair_source = mmsim::FairValueSource::Optlib;
    c.hedge.enabled = true;
    c.hedge.band_shares = 500;
    run(state, c);
}

void BM_SessionEverything(benchmark::State& state) {
    mmsim::BacktestConfig c;
    c.fair_source = mmsim::FairValueSource::Optlib;
    c.hedge.enabled = true;
    c.hedge.band_shares = 500;
    c.flow.informed_share = 0.3;
    c.mm.skew_per_contract = 0.1;
    c.mm_vol = 0.14;
    c.vol_estimator.enabled = true;
    run(state, c);
}
#endif

}  // namespace

BENCHMARK(BM_SessionRandomWalk)->Unit(benchmark::kMillisecond);
#ifdef MMSIM_WITH_OPTLIB
BENCHMARK(BM_SessionOptlibHedged)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_SessionEverything)->Unit(benchmark::kMillisecond);
#endif
