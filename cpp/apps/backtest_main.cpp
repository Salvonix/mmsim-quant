// mmsim_backtest: run one simulated session and print the results.
//
//   mmsim_backtest              random-walk fair value, seed 1
//   mmsim_backtest 7            seed 7 (both the fair value and the simulated traders)
//   mmsim_backtest 7 constant   fair value never moves: P&L is all spread
//   mmsim_backtest 7 optlib     SPY moves at random; optlib prices the option from it
//                               (needs -DMMSIM_WITH_OPTLIB=ON)
//
// Options, after the mode, in any order:
//   hedge [band]     delta-hedge the options with SPY, rebalancing beyond +/- band shares (default 100)
//   skew X           lean the quotes X ticks per contract held against the position
//   mmvol X          the market maker prices with vol X (e.g. 0.14) instead of the market's 0.15
//   informed X       share X (0 to 1) of the aggressive traders know the fair value 10 s ahead
//   learnvol         the market maker estimates the market's vol from other traders' quotes
//   csv NAME [secs]  write the event log: NAME_samples.csv (the state every secs seconds,
//                    default 5) and NAME_fills.csv (every fill of the market maker)
//
//   mmsim_backtest 7 optlib hedge 500 skew 0.1 mmvol 0.14 informed 0.3
//   mmsim_backtest 7 optlib hedge 500 mmvol 0.14 learnvol
//   mmsim_backtest 7 optlib hedge 500 csv runs/day7

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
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

// Reads a whole argument as a number: "0.1" works, "0.1x" or "abc" do not.
bool to_number(const char* text, double& out) {
    char* rest = nullptr;
    out = std::strtod(text, &rest);
    return rest != text && *rest == '\0';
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

    std::string csv_name;  // empty: no event log
    for (int i = 3; i < argc; ++i) {
        const std::string opt = argv[i];
        double value = 0.0;
        const bool has_value = i + 1 < argc && to_number(argv[i + 1], value);
        if (opt == "learnvol") {
            config.vol_estimator.enabled = true;
        } else if (opt == "csv") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "csv needs a file name after it\n");
                return 2;
            }
            csv_name = argv[++i];
            double secs = 5.0;
            if (i + 1 < argc && to_number(argv[i + 1], secs)) {
                if (secs <= 0.0) {
                    std::fprintf(stderr, "csv interval must be > 0 seconds\n");
                    return 2;
                }
                ++i;
            }
            config.record_every = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::duration<double>(secs));
        } else if (opt == "hedge") {
            config.hedge.enabled = true;
            if (has_value) {  // the band is optional
                if (value < 0.0) {
                    std::fprintf(stderr, "hedge band must be >= 0 shares\n");
                    return 2;
                }
                config.hedge.band_shares = value;
                ++i;
            }
        } else if (opt == "skew" || opt == "mmvol" || opt == "informed") {
            if (!has_value || value < 0.0) {
                std::fprintf(stderr, "%s needs a number >= 0 after it\n", opt.c_str());
                return 2;
            }
            if (opt == "skew") config.mm.skew_per_contract = value;
            if (opt == "mmvol") config.mm_vol = value;
            if (opt == "informed") config.flow.informed_share = value;
            ++i;
        } else {
            std::fprintf(stderr,
                         "unknown option '%s': use hedge [band], skew X, mmvol X, informed X, learnvol, csv NAME [secs]\n",
                         opt.c_str());
            return 2;
        }
    }

    mmsim::BacktestResult r;
    try {
        r = mmsim::run_backtest(config);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }

    if (!csv_name.empty()) {
        const std::string samples_path = csv_name + "_samples.csv";
        const std::string fills_path = csv_name + "_fills.csv";
        std::ofstream samples(samples_path);
        std::ofstream fills(fills_path);
        if (!samples || !fills) {
            std::fprintf(stderr, "error: cannot write %s (does the folder exist?)\n", samples_path.c_str());
            return 1;
        }
        mmsim::write_samples_csv(samples, r.samples, config.start);
        mmsim::write_fills_csv(fills, r.fill_log, config.start);
        std::printf("event log: %s (%zu rows), %s (%zu rows)\n\n", samples_path.c_str(), r.samples.size(),
                    fills_path.c_str(), r.fill_log.size());
    }

    std::printf("mmsim backtest: %s, one 6h30 session, seed %llu%s%s\n", config.symbol.c_str(),
                static_cast<unsigned long long>(config.fair_seed), mode_text,
                config.hedge.enabled ? ", delta-hedged" : "");
    if (config.mm.skew_per_contract > 0.0 || config.mm_vol > 0.0 || config.flow.informed_share > 0.0 ||
        config.vol_estimator.enabled) {
        const double mm_vol = config.mm_vol > 0.0 ? config.mm_vol : config.pricing.vol;
        std::printf("  skew %.2f ticks/contract, market vol %.1f%%, market maker vol %.1f%%, informed %.0f%%\n",
                    config.mm.skew_per_contract, config.pricing.vol * 100.0, mm_vol * 100.0,
                    config.flow.informed_share * 100.0);
        if (config.vol_estimator.enabled) std::printf("  the market maker estimates vol from other traders' quotes\n");
    }
    std::printf("\nmarket\n");
    if (config.fair_source == mmsim::FairValueSource::Optlib) {
        std::printf("  SPY                    %.2f -> %.2f $\n", r.start_spot, r.final_spot);
    }
    std::printf("  fair value             %.2f -> %.2f $\n", r.start_theo / 100.0, r.final_theo / 100.0);
    if (r.mm_start_theo != r.start_theo) {
        std::printf("  market maker's theo    %.2f at the start\n", r.mm_start_theo / 100.0);
    }
    if (config.vol_estimator.enabled) {
        std::printf("  market maker's vol     %.2f%% -> %.2f%% (%zu readings; market %.1f%%)\n", r.mm_start_vol * 100.0,
                    r.mm_final_vol * 100.0, r.vol_readings, config.pricing.vol * 100.0);
    }
    std::printf("  simulated orders       %zu passive, %zu aggressive (%zu informed), %zu cancels\n",
                r.flow.passive, r.flow.aggressive, r.flow.informed, r.flow.cancels);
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

    if (r.attribution.available) {
        const mmsim::PnlAttribution& a = r.attribution;
        std::printf("\nwhere the P&L came from (against the market's fair value)\n");
        dollars("spread earned (edge)", a.edge);
        dollars("options: delta", a.delta);
        dollars("options: gamma", a.gamma);
        dollars("options: theta", a.theta);
        dollars("options: other", a.other);
        dollars("options: tick rounding", a.ticks);
        dollars("hedge: SPY moves", a.hedge_move);
        dollars("hedge: spread paid", -a.hedge_cost);
        dollars("total", a.total());
        std::printf("  ----\n");
        dollars("direction left (delta+hedge)", a.delta + a.hedge_move);
        dollars("vol P&L (gamma+theta)", a.gamma + a.theta);
        std::printf("  %-26s %+10.0f $   (fair value move %.0f s after our fills; part of delta)\n",
                    "markout", a.markout,
                    std::chrono::duration<double>(config.markout_horizon).count());
    }
    return 0;
}