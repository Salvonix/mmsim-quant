#include "mmsim/backtest/backtest.hpp"

#include <memory>
#include <stdexcept>

#include "mmsim/sim/sim_venue.hpp"
#include "mmsim/sim/spot_path.hpp"
#include "mmsim/venue/clock.hpp"

#ifdef MMSIM_WITH_OPTLIB
#include "mmsim/sim/optlib_fair_value.hpp"
#endif

namespace mmsim {

BacktestResult run_backtest(BacktestConfig config) {
    config.flow.symbol = config.symbol;
    config.mm.symbol = config.symbol;
    if (config.hedge.enabled && config.fair_source != FairValueSource::Optlib) {
        throw std::invalid_argument("delta hedging needs FairValueSource::Optlib: only optlib gives a delta");
    }
    const Timestamp end = config.start + config.duration;

    ManualClock clock{config.start};
    SimVenue venue{clock};
    venue.list_symbol(config.symbol);

    std::unique_ptr<SpotPath> spot;  // Optlib only; must outlive `fair`, which refers to it
    std::unique_ptr<FairValueModel> fair;
    std::unique_ptr<DeltaHedger> hedger;  // Optlib with hedge.enabled only
    switch (config.fair_source) {
    case FairValueSource::Constant:
        fair = std::make_unique<ConstantFairValue>(config.start_price);
        break;
    case FairValueSource::RandomWalk:
        fair = std::make_unique<RandomWalkFairValue>(config.start_price, config.start, config.fair_step,
                                                     config.fair_seed);
        break;
    case FairValueSource::Optlib: {
#ifdef MMSIM_WITH_OPTLIB
        auto contract = parse_occ(config.symbol);
        if (!contract) throw std::invalid_argument("not an OCC option symbol: " + config.symbol);
        spot = std::make_unique<GbmSpotPath>(config.spot_start, config.start, config.fair_step,
                                             config.spot_vol, config.fair_seed);
        auto priced = std::make_unique<OptlibFairValue>(*contract, config.pricing, *spot);
        if (config.hedge.enabled) {
            OptlibFairValue* p = priced.get();
            hedger = std::make_unique<DeltaHedger>(
                config.hedge, [p](Timestamp t) { return p->spot(t); },
                [p](Timestamp t) { return p->greeks(t).delta; });
        }
        fair = std::move(priced);
        break;
#else
        throw std::invalid_argument("FairValueSource::Optlib needs optlib: configure with -DMMSIM_WITH_OPTLIB=ON");
#endif
    }
    }

    SimpleMarketMaker mm{config.mm, venue, *fair};
    venue.set_listener(&mm);
    OrderFlowGenerator flow{config.flow, venue, *fair, config.start};

    BacktestResult result;
    result.start_theo = fair->fair_value(config.start);
    if (spot) result.start_spot = spot->spot(config.start);
    // After every market event: the market maker requotes, then the hedger catches up with
    // any fills (the position may have changed during the event or the requote).
    auto step = [&](Timestamp t) {
        mm.decide(t);
        if (hedger) hedger->rebalance(t, mm.position());
    };
    step(config.start);
    flow.run_until(clock, end, step);

    result.flow = flow.stats();
    result.mm = mm.stats();
    result.final_theo = fair->fair_value(end);
    if (spot) result.final_spot = spot->spot(end);
    result.final_position = mm.position();
    result.cash = mm.cash();
    result.total_pnl = mm.pnl(result.final_theo);
    result.edge_pnl = mm.edge();
    result.inventory_pnl = result.total_pnl - result.edge_pnl;
    result.total_pnl_hedged = static_cast<double>(result.total_pnl);
    if (hedger) {
        result.hedge = hedger->stats();
        result.final_hedge_shares = hedger->shares();
        result.hedge_pnl = hedger->pnl(result.final_spot);
        result.total_pnl_hedged += result.hedge_pnl;
    }
    return result;
}

}  // namespace mmsim