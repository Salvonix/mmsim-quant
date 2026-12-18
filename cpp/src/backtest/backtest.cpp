#include "mmsim/backtest/backtest.hpp"

#include <memory>

#include "mmsim/sim/sim_venue.hpp"
#include "mmsim/venue/clock.hpp"

namespace mmsim {

BacktestResult run_backtest(BacktestConfig config) {
    config.flow.symbol = config.symbol;
    config.mm.symbol = config.symbol;
    const Timestamp end = config.start + config.duration;

    ManualClock clock{config.start};
    SimVenue venue{clock};
    venue.list_symbol(config.symbol);

    std::unique_ptr<FairValueModel> fair;
    if (config.constant_fair_value) {
        fair = std::make_unique<ConstantFairValue>(config.start_price);
    } else {
        fair = std::make_unique<RandomWalkFairValue>(config.start_price, config.start, config.fair_step,
                                                     config.fair_seed);
    }

    SimpleMarketMaker mm{config.mm, venue, *fair};
    venue.set_listener(&mm);
    OrderFlowGenerator flow{config.flow, venue, *fair, config.start};

    BacktestResult result;
    result.start_theo = fair->fair_value(config.start);
    mm.decide(config.start);
    flow.run_until(clock, end, [&mm](Timestamp t) { mm.decide(t); });

    result.flow = flow.stats();
    result.mm = mm.stats();
    result.final_theo = fair->fair_value(end);
    result.final_position = mm.position();
    result.cash = mm.cash();
    result.total_pnl = mm.pnl(result.final_theo);
    result.edge_pnl = mm.edge();
    result.inventory_pnl = result.total_pnl - result.edge_pnl;
    return result;
}

}  // namespace mmsim