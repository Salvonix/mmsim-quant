// mmsim_vol_sweep: can the market maker find the market's vol by itself, and how fast?
//
//   mmsim_vol_sweep                 20 sessions per row
//   mmsim_vol_sweep 50              50 sessions per row
//
// The market prices the option at 15% vol. The market maker starts from another vol and
// either keeps it ("fixed") or estimates the market's vol from other traders' quotes with
// a given weight per reading ("learn w"). Every row runs the same seeds, hedged (band 500).
//
//   end vol    average vol the market maker prices with at the end of the session
//   vol sd     how much that end vol varies from session to session
//   fills      average fills per session (a market maker stuck at its limit barely trades)
//   edge       average spread earned, against the market's fair value
//   total      average total P&L, hedged and after all costs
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
    if (sessions < 2) {
        std::fprintf(stderr, "need at least 2 sessions\n");
        return 2;
    }
    const double start_vols[] = {0.15, 0.14, 0.17};
    const double weights[] = {0.0, 0.02, 0.005, 0.001, 0.0002};  // 0 = fixed vol, no estimation

    std::printf("vol estimation: market at 15%% vol, %d optlib sessions per row, hedge band 500\n\n", sessions);
    std::printf("%6s %10s %9s %8s %9s %10s %10s\n", "start", "estimate", "end vol", "vol sd", "fills", "edge $",
                "total $");

    try {
        for (double start : start_vols) {
            for (double weight : weights) {
                std::vector<double> end_vol;
                double fills = 0.0, edge = 0.0, total = 0.0;
                for (int s = 1; s <= sessions; ++s) {
                    mmsim::BacktestConfig c;
                    c.fair_source = mmsim::FairValueSource::Optlib;
                    c.fair_seed = static_cast<std::uint64_t>(s);
                    c.flow.seed = static_cast<std::uint64_t>(s);
                    c.hedge.enabled = true;
                    c.hedge.band_shares = 500.0;
                    c.mm_vol = start;
                    if (weight > 0.0) {
                        c.vol_estimator.enabled = true;
                        c.vol_estimator.weight = weight;
                    }
                    const mmsim::BacktestResult r = mmsim::run_backtest(c);
                    end_vol.push_back(r.mm_final_vol * 100.0);
                    fills += static_cast<double>(r.mm.fills);
                    edge += static_cast<double>(r.edge_pnl);
                    total += r.total_pnl_hedged;
                }
                const double n = sessions;
                const Summary v = summarize(end_vol);
                char label[32];
                if (weight > 0.0) {
                    std::snprintf(label, sizeof label, "learn %g", weight);
                } else {
                    std::snprintf(label, sizeof label, "fixed");
                }
                std::printf("%5.0f%% %10s %8.2f%% %8.2f %9.0f %10.0f %10.0f\n", start * 100.0, label, v.mean, v.sd,
                            fills / n, edge / n, total / n);
            }
            std::printf("\n");
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}