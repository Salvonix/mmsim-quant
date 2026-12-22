// mmsim_skew_sweep: how hard should the market maker lean against its inventory?
//
//   mmsim_skew_sweep                       20 sessions per skew, hedge band 500, default skews
//   mmsim_skew_sweep 50                    50 sessions per skew
//   mmsim_skew_sweep 50 1000 0 0.05 0.2    50 sessions, band 1000, only these skews
//
// Each session is the optlib backtest, delta-hedged, with its own seed. Every skew runs on
// the same seeds, so the rows compare the same markets. Skew is in ticks per contract held:
// long 20 at skew 0.1 moves both quotes 2 ticks down.
//
//   |pos|      average |position| in contracts over the session
//   edge       average spread earned on the options
//   hedge $    average spread paid on SPY
//   risk       standard deviation over sessions of options inventory + hedge P&L, costs excluded
//   total      average total P&L, hedged and after all costs
//   total sd   standard deviation of that total
//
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

}  // namespace

int main(int argc, char** argv) {
    const int sessions = argc > 1 ? std::atoi(argv[1]) : 20;
    const double band = argc > 2 ? std::atof(argv[2]) : 500.0;
    std::vector<double> skews;
    for (int i = 3; i < argc; ++i) skews.push_back(std::atof(argv[i]));
    if (skews.empty()) skews = {0.0, 0.02, 0.05, 0.1, 0.2, 0.4};
    if (sessions < 2 || band < 0.0) {
        std::fprintf(stderr, "need at least 2 sessions and a band >= 0\n");
        return 2;
    }

    std::printf("inventory skew sweep: %d optlib sessions per skew (seeds 1-%d), hedge band %.0f shares\n\n",
                sessions, sessions, band);
    std::printf("%8s %8s %10s %10s %10s %10s %10s %10s\n", "skew", "|pos|", "fills", "edge $", "hedge $",
                "risk $", "total $", "total sd");

    try {
        for (double skew : skews) {
            std::vector<double> risk, total;
            double pos = 0.0, fills = 0.0, edge = 0.0, cost = 0.0;
            for (int s = 1; s <= sessions; ++s) {
                mmsim::BacktestConfig c;
                c.fair_source = mmsim::FairValueSource::Optlib;
                c.fair_seed = static_cast<std::uint64_t>(s);
                c.flow.seed = static_cast<std::uint64_t>(s);
                c.hedge.enabled = true;
                c.hedge.band_shares = band;
                c.mm.skew_per_contract = skew;
                const mmsim::BacktestResult r = mmsim::run_backtest(c);
                pos += r.mm.mean_abs_position();
                fills += static_cast<double>(r.mm.fills);
                edge += static_cast<double>(r.edge_pnl);
                cost += r.hedge.cost;
                risk.push_back(static_cast<double>(r.inventory_pnl) + r.hedge_pnl + r.hedge.cost);
                total.push_back(r.total_pnl_hedged);
            }
            const double n = sessions;
            const Summary t = summarize(total);
            std::printf("%8.2f %8.1f %10.0f %10.0f %10.0f %10.0f %10.0f %10.0f\n", skew, pos / n, fills / n,
                        edge / n, cost / n, summarize(risk).sd, t.mean, t.sd);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}