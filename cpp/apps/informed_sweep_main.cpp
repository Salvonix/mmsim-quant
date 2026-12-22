// mmsim_informed_sweep: does leaning against inventory help once some traders are informed?
//
//   mmsim_informed_sweep          20 sessions per row, hedge band 500
//   mmsim_informed_sweep 50 1000  50 sessions per row, hedge band 1000
//
// Runs the optlib backtest, delta-hedged, for every pair of (share of informed traders,
// inventory skew), on the same seeds. Informed traders know the fair value 10 s ahead.
//
//   |pos|      average |position| in contracts
//   edge       average spread earned, against the market's fair value at each fill
//   adverse    average options inventory + hedge P&L, costs included: what the price moves
//              after the fills cost (informed traders make it negative)
//   total      average total P&L, hedged and after all costs
//   total sd   standard deviation of that total over the sessions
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
    if (sessions < 2 || band < 0.0) {
        std::fprintf(stderr, "need at least 2 sessions and a band >= 0\n");
        return 2;
    }
    const double informed_shares[] = {0.0, 0.25, 0.5};
    const double skews[] = {0.0, 0.1, 0.2, 0.4};

    std::printf("informed traders x inventory skew: %d optlib sessions per row, hedge band %.0f shares\n\n",
                sessions, band);
    std::printf("%9s %6s %8s %10s %10s %10s %10s\n", "informed", "skew", "|pos|", "edge $", "adverse $",
                "total $", "total sd");

    try {
        for (double informed : informed_shares) {
            for (double skew : skews) {
                std::vector<double> total;
                double pos = 0.0, edge = 0.0, adverse = 0.0;
                for (int s = 1; s <= sessions; ++s) {
                    mmsim::BacktestConfig c;
                    c.fair_source = mmsim::FairValueSource::Optlib;
                    c.fair_seed = static_cast<std::uint64_t>(s);
                    c.flow.seed = static_cast<std::uint64_t>(s);
                    c.flow.informed_share = informed;
                    c.hedge.enabled = true;
                    c.hedge.band_shares = band;
                    c.mm.skew_per_contract = skew;
                    const mmsim::BacktestResult r = mmsim::run_backtest(c);
                    pos += r.mm.mean_abs_position();
                    edge += static_cast<double>(r.edge_pnl);
                    adverse += static_cast<double>(r.inventory_pnl) + r.hedge_pnl;
                    total.push_back(r.total_pnl_hedged);
                }
                const double n = sessions;
                const Summary t = summarize(total);
                std::printf("%8.0f%% %6.2f %8.1f %10.0f %10.0f %10.0f %10.0f\n", informed * 100.0, skew, pos / n,
                            edge / n, adverse / n, t.mean, t.sd);
            }
            std::printf("\n");
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}