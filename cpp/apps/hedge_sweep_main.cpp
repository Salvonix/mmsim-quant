// mmsim_hedge_sweep: how wide should the delta-hedge band be?
//
//   mmsim_hedge_sweep                   20 sessions per band, default bands
//   mmsim_hedge_sweep 50                50 sessions per band
//   mmsim_hedge_sweep 50 100 500 2000   50 sessions, only these bands (shares)
//
// Each session is the optlib backtest with its own seed (SPY path and simulated traders).
// For every band, the same seeds are run, so the bands are compared on the same markets.
// The options trading does not depend on the hedge, so only the hedge's effect is compared:
//
//   risk  = standard deviation, over sessions, of options inventory P&L + hedge P&L
//           (the P&L from price moves that is left after hedging, spread costs excluded)
//   cost  = average spread paid on SPY per session
//   net   = average of options inventory P&L + hedge P&L, spread costs included
//
// The "none" row is no hedge at all: its risk is the raw inventory risk.
// Needs -DMMSIM_WITH_OPTLIB=ON.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <vector>

#include "mmsim/backtest/backtest.hpp"

namespace {

struct Summary {
    double mean = 0.0;
    double sd = 0.0;
};

Summary summarize(const std::vector<double>& x) {
    Summary s;
    if (x.empty()) return s;
    for (double v : x) s.mean += v;
    s.mean /= static_cast<double>(x.size());
    if (x.size() > 1) {
        for (double v : x) s.sd += (v - s.mean) * (v - s.mean);
        s.sd = std::sqrt(s.sd / static_cast<double>(x.size() - 1));
    }
    return s;
}

mmsim::BacktestConfig session(std::uint64_t seed) {
    mmsim::BacktestConfig c;
    c.fair_source = mmsim::FairValueSource::Optlib;
    c.fair_seed = seed;
    c.flow.seed = seed;
    return c;
}

}  // namespace

int main(int argc, char** argv) {
    const int sessions = argc > 1 ? std::atoi(argv[1]) : 20;
    std::vector<double> bands;
    for (int i = 2; i < argc; ++i) bands.push_back(std::atof(argv[i]));
    if (bands.empty()) bands = {0, 100, 250, 500, 1000, 2000, 4000};
    if (sessions < 2) {
        std::fprintf(stderr, "need at least 2 sessions per band\n");
        return 2;
    }

    std::printf("delta-hedge band sweep: %d optlib sessions per band (seeds 1-%d)\n\n", sessions, sessions);
    std::printf("%10s %10s %12s %12s %12s %12s\n", "band", "trades", "shares", "cost $", "risk $", "net $");

    try {
        // No hedge: the raw inventory P&L of each session.
        std::vector<double> raw;
        for (int s = 1; s <= sessions; ++s) {
            raw.push_back(static_cast<double>(mmsim::run_backtest(session(s)).inventory_pnl));
        }
        const Summary none = summarize(raw);
        std::printf("%10s %10s %12s %12s %12.0f %12.0f\n", "none", "-", "-", "0", none.sd, none.mean);

        for (double band : bands) {
            std::vector<double> before_cost, after_cost;
            double trades = 0.0, shares = 0.0, cost = 0.0;
            for (int s = 1; s <= sessions; ++s) {
                mmsim::BacktestConfig c = session(s);
                c.hedge.enabled = true;
                c.hedge.band_shares = band;
                const mmsim::BacktestResult r = mmsim::run_backtest(c);
                const double hedged = static_cast<double>(r.inventory_pnl) + r.hedge_pnl;
                after_cost.push_back(hedged);
                before_cost.push_back(hedged + r.hedge.cost);
                trades += static_cast<double>(r.hedge.trades);
                shares += r.hedge.shares_traded;
                cost += r.hedge.cost;
            }
            const double n = sessions;
            std::printf("%10.0f %10.0f %12.0f %12.0f %12.0f %12.0f\n", band, trades / n, shares / n, cost / n,
                        summarize(before_cost).sd, summarize(after_cost).mean);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }

    std::printf("\nrisk: standard deviation of options inventory + hedge P&L, spread costs excluded\n");
    std::printf("net:  average of options inventory + hedge P&L, spread costs included\n");
    return 0;
}