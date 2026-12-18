#pragma once

#include <chrono>
#include <cstdint>

#include "mmsim/sim/order_flow.hpp"
#include "mmsim/strategy/simple_market_maker.hpp"

namespace mmsim {

struct BacktestConfig {
    Symbol symbol = "SPY261218C00600000";
    Timestamp start{};
    std::chrono::nanoseconds duration = std::chrono::minutes{390};  // one US session, 6h30

    // The market's fair value: a random walk from start_price, one step every fair_step.
    // With constant_fair_value, it never moves (no price risk: P&L is all edge).
    Price start_price = 500;  // $5.00
    std::chrono::nanoseconds fair_step = std::chrono::seconds{1};
    std::uint64_t fair_seed = 1;
    bool constant_fair_value = false;

    OrderFlowConfig flow;    // its symbol is set to `symbol`
    MarketMakerConfig mm;    // its symbol is set to `symbol`
};

struct BacktestResult {
    OrderFlowStats flow;
    MarketMakerStats mm;
    Price start_theo = 0;
    Price final_theo = 0;
    Qty final_position = 0;
    std::int64_t cash = 0;
    std::int64_t total_pnl = 0;      // cash + final position at the final theo
    std::int64_t edge_pnl = 0;       // spread earned on fills
    std::int64_t inventory_pnl = 0;  // total - edge: from holding a position while theo moved
};

// Runs one session: a SimVenue with one book, simulated traders around the fair value,
// and the SimpleMarketMaker quoting around the same fair value. The market maker decides
// after every market event. Same config, same result.
BacktestResult run_backtest(BacktestConfig config);

}  // namespace mmsim