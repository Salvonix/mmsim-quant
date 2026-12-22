#include <doctest/doctest.h>

#include <chrono>
#include <sstream>
#include <string>

#include "mmsim/backtest/backtest.hpp"
#include "mmsim/backtest/recorder.hpp"

using namespace mmsim;
using namespace std::chrono_literals;

namespace {

std::size_t count_lines(const std::string& s) {
    std::size_t n = 0;
    for (char c : s) n += c == '\n';
    return n;
}

}  // namespace

TEST_CASE("no event log unless asked for") {
    BacktestConfig c;
    c.duration = 10min;
    const BacktestResult r = run_backtest(c);
    CHECK(r.samples.empty());
    CHECK(r.fill_log.empty());
}

TEST_CASE("samples come every interval, from the start to the end, and match the totals") {
    BacktestConfig c;  // random walk
    c.duration = 30min;
    c.record_every = 10s;
    const BacktestResult r = run_backtest(c);

    REQUIRE(r.samples.size() > 100);
    CHECK(r.samples.front().t == c.start);
    CHECK(r.samples.back().t == c.start + c.duration);
    // Every interval has a sample (the flow sends ~5 events a second, so none is skipped),
    // taken at the first event at or after its time.
    CHECK(r.samples.size() == doctest::Approx(30 * 6 + 1).epsilon(0.02));
    for (std::size_t i = 1; i < r.samples.size(); ++i) CHECK(r.samples[i].t > r.samples[i - 1].t);

    const SessionSample& last = r.samples.back();
    CHECK(last.pnl == doctest::Approx(r.total_pnl_hedged));
    CHECK(last.edge == static_cast<double>(r.edge_pnl));
    CHECK(last.position == r.final_position);
    CHECK(last.fair == r.final_theo);
    CHECK(last.fills == r.mm.fills);
}

TEST_CASE("the fill log has every fill, and positions add up") {
    BacktestConfig c;
    c.duration = 30min;
    c.record_every = 60s;
    const BacktestResult r = run_backtest(c);
    REQUIRE(r.fill_log.size() == r.mm.fills);
    Qty position = 0;
    for (const FillRecord& f : r.fill_log) {
        position += f.side == Side::Buy ? f.qty : -f.qty;
        CHECK(f.position == position);
    }
    CHECK(position == r.final_position);
}

TEST_CASE("recording does not change the session") {
    BacktestConfig c;
    c.duration = 30min;
    const BacktestResult plain = run_backtest(c);
    c.record_every = 5s;
    const BacktestResult recorded = run_backtest(c);
    CHECK(plain.total_pnl == recorded.total_pnl);
    CHECK(plain.mm.fills == recorded.mm.fills);
}

TEST_CASE("CSV output has a header and one line per row") {
    BacktestConfig c;
    c.duration = 5min;
    c.record_every = 30s;
    const BacktestResult r = run_backtest(c);

    std::ostringstream samples, fills;
    write_samples_csv(samples, r.samples, c.start);
    write_fills_csv(fills, r.fill_log, c.start);
    CHECK(samples.str().rfind("seconds,spot,fair,mm_theo", 0) == 0);
    CHECK(count_lines(samples.str()) == r.samples.size() + 1);
    CHECK(fills.str().rfind("seconds,side,price,qty,fair,position", 0) == 0);
    CHECK(count_lines(fills.str()) == r.fill_log.size() + 1);
    CHECK(samples.str().find("\n0.000,") != std::string::npos);  // the first sample at second 0
}

TEST_CASE("a negative interval is rejected") {
    BacktestConfig c;
    c.record_every = -1s;
    CHECK_THROWS_AS(run_backtest(c), std::invalid_argument);
}

#ifdef MMSIM_WITH_OPTLIB
TEST_CASE("with optlib, samples carry SPY, the vol and the running attribution") {
    BacktestConfig c;
    c.fair_source = FairValueSource::Optlib;
    c.duration = 60min;
    c.hedge.enabled = true;
    c.hedge.band_shares = 500;
    c.mm_vol = 0.14;
    c.vol_estimator.enabled = true;
    c.record_every = 30s;
    const BacktestResult r = run_backtest(c);

    const SessionSample& first = r.samples.front();
    const SessionSample& last = r.samples.back();
    CHECK(first.spot == 600.0);
    CHECK(first.mm_vol == 0.14);
    CHECK(last.mm_vol == doctest::Approx(r.mm_final_vol));
    CHECK(last.mm_vol > 0.145);  // the estimate climbed toward the market's 15%
    CHECK(last.pnl == doctest::Approx(r.total_pnl_hedged));
    // The running attribution at the end is the session's attribution.
    const PnlAttribution& a = r.attribution;
    CHECK(last.delta == doctest::Approx(a.delta));
    CHECK(last.hedge_move == doctest::Approx(a.hedge_move));
    CHECK(last.hedge_cost == doctest::Approx(a.hedge_cost));
    CHECK(last.edge + last.delta + last.gamma + last.theta + last.other + last.ticks + last.hedge_move -
              last.hedge_cost ==
          doctest::Approx(last.pnl).epsilon(1e-9));
}
#endif
