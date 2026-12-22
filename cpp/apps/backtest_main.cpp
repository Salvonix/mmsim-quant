// mmsim_backtest: run one simulated session and print the results.
//
//   mmsim_backtest              random-walk fair value, seed 1
//   mmsim_backtest 7            seed 7 (both the fair value and the simulated traders)
//   mmsim_backtest 7 constant   fair value never moves: P&L is all spread
//   mmsim_backtest 7 optlib     SPY moves at random; optlib prices the option from it
//                               (needs -DMMSIM_WITH_OPTLIB=ON)
//   mmsim_backtest 7 optlib hedge       same, and delta-hedge the options with SPY
//   mmsim_backtest 7 optlib hedge 500   same, rebalancing only beyond +/- 500 shares

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>

#include "mmsim/backtest/backtest.hpp"

namespace {

void money(const char* label, std::int64_t ticks_times_contracts) {
    // 1 tick ($0.01) x 1 contract (100 shares) = $1
    std::printf("  %-26s %+10lld $\n", label, static_cast<long long>(ticks_times_contracts));
}

void dollars(const char* label, double amount) {
    std::printf("  %-26s %+10.0f $\n", label, amount);
}

}  // namespace

int main(int argc, char** argv) {
    mmsim::BacktestConfig config;
    if (argc > 1) {
        const std::uint64_t seed = std::strtoull(argv[1], nullptr, 10);
        config.fair_seed = seed;
        config.flow.seed = seed;
    }
    const std::string mode = argc > 2 ? argv[2] : "random";
    const char* mode_text = ", random-walk fair value";
    if (mode == "constant") {
        config.fair_source = mmsim::FairValueSource::Constant;
        mode_text = ", constant fair value";
    } else if (mode == "optlib") {
        config.fair_source = mmsim::FairValueSource::Optlib;
        mode_text = ", fair value priced by optlib";
    } else if (mode != "random") {
        std::fprintf(stderr, "unknown mode '%s': use random, constant or optlib\n", mode.c_str());
        return 2;
    }

    if (argc > 3) {
        if (std::string(argv[3]) != "hedge") {
            std::fprintf(stderr, "unknown option '%s': only 'hedge' is supported\n", argv[3]);
            return 2;
        }
        config.hedge.enabled = true;

        if (argc > 4) {
            char* rest = nullptr;
            const double band = std::strtod(argv[4], &rest);
            if (rest == argv[4] || *rest != '\0' || band < 0.0) {
                std::fprintf(stderr, "band must be a number of shares >= 0, got '%s'\n", argv[4]);
                return 2;
            }
            config.hedge.band_shares = band;
        }
    }

    mmsim::BacktestResult r;
    try {
        r = mmsim::run_backtest(config);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }

    std::printf("mmsim backtest: %s, one 6h30 session, seed %llu%s%s\n", config.symbol.c_str(),
                static_cast<unsigned long long>(config.fair_seed), mode_text,
                config.hedge.enabled ? ", delta-hedged" : "");
    std::printf("\nmarket\n");
    if (config.fair_source == mmsim::FairValueSource::Optlib) {
        std::printf("  SPY                    %.2f -> %.2f $\n", r.start_spot, r.final_spot);
    }
    std::printf("  fair value             %.2f -> %.2f $\n", r.start_theo / 100.0, r.final_theo / 100.0);
    std::printf("  simulated orders       %zu passive, %zu aggressive, %zu cancels\n", r.flow.passive,
                r.flow.aggressive, r.flow.cancels);
    std::printf("\nmarket maker (quotes theo +/- %lld ticks, %lld per side, limit %lld)\n",
                static_cast<long long>(config.mm.half_spread), static_cast<long long>(config.mm.quote_qty),
                static_cast<long long>(config.mm.max_position));
    std::printf("  orders / modifies      %zu / %zu\n", r.mm.orders_sent, r.mm.modifies);
    std::printf("  fills / volume         %zu / %lld contracts\n", r.mm.fills, static_cast<long long>(r.mm.volume));
    std::printf("  max |position|         %lld\n", static_cast<long long>(r.mm.max_abs_position));
    std::printf("  final position         %lld\n", static_cast<long long>(r.final_position));
    std::printf("\nP&L (ticks x contracts = $ with the 100-share multiplier)\n");
    money("spread earned (edge)", r.edge_pnl);
    money("inventory", r.inventory_pnl);
    money("total", r.total_pnl);

    if (config.hedge.enabled) {
        std::printf("\ndelta hedge (SPY, rebalanced beyond +/- %.0f shares, half spread $%.3f)\n",
                    config.hedge.band_shares, config.hedge.half_spread);
        std::printf("  trades / shares        %zu / %.0f\n", r.hedge.trades, r.hedge.shares_traded);
        std::printf("  final SPY position     %+.0f shares\n", r.final_hedge_shares);
        dollars("hedge P&L", r.hedge_pnl);
        dollars("  of which spread paid", -r.hedge.cost);
        dollars("options inventory + hedge", static_cast<double>(r.inventory_pnl) + r.hedge_pnl);
        dollars("total, hedged", r.total_pnl_hedged);
    }
    return 0;
}