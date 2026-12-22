#include "mmsim/backtest/backtest.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>

#include "mmsim/sim/sim_venue.hpp"
#include "mmsim/sim/spot_path.hpp"
#include "mmsim/venue/clock.hpp"

#ifdef MMSIM_WITH_OPTLIB
#include "mmsim/sim/optlib_fair_value.hpp"
#endif

namespace mmsim {

namespace {

// One copy of the market's fair value: the model and, with Optlib, the SPY path it reads.
// Copies built from the same config follow exactly the same path (same seed), which is how
// the informed traders see the future and the market maker gets its own model without
// moving the market's model forward or sideways.
struct Model {
    std::unique_ptr<SpotPath> spot;        // Optlib only; must outlive `fair`, which refers to it
    std::unique_ptr<FairValueModel> fair;
    std::function<double(Timestamp)> spot_at;   // Optlib only: SPY price
    std::function<double(Timestamp)> delta_at;  // Optlib only: option delta in this model
    std::function<double()> vol;                // Optlib only: the vol it prices with...
    std::function<void(double)> set_vol;        // ...which can be changed
    std::function<std::optional<double>(double, Timestamp)> implied;  // Optlib only: implied vol of a price
};

Model make_model(const BacktestConfig& config, double vol) {
    Model m;
    switch (config.fair_source) {
    case FairValueSource::Constant:
        m.fair = std::make_unique<ConstantFairValue>(config.start_price);
        break;
    case FairValueSource::RandomWalk:
        m.fair = std::make_unique<RandomWalkFairValue>(config.start_price, config.start, config.fair_step,
                                                       config.fair_seed);
        break;
    case FairValueSource::Optlib: {
#ifdef MMSIM_WITH_OPTLIB
        auto contract = parse_occ(config.symbol);
        if (!contract) throw std::invalid_argument("not an OCC option symbol: " + config.symbol);
        m.spot = std::make_unique<GbmSpotPath>(config.spot_start, config.start, config.fair_step,
                                               config.spot_vol, config.fair_seed);
        PricingInputs inputs = config.pricing;
        inputs.vol = vol;
        auto priced = std::make_unique<OptlibFairValue>(*contract, inputs, *m.spot);
        OptlibFairValue* p = priced.get();
        m.spot_at = [p](Timestamp t) { return p->spot(t); };
        m.delta_at = [p](Timestamp t) { return p->greeks(t).delta; };
        m.vol = [p] { return p->vol(); };
        m.set_vol = [p](double v) { p->set_vol(v); };
        m.implied = [p](double price, Timestamp t) { return p->implied_vol(price, t); };
        m.fair = std::move(priced);
        break;
#else
        (void)vol;
        throw std::invalid_argument("FairValueSource::Optlib needs optlib: configure with -DMMSIM_WITH_OPTLIB=ON");
#endif
    }
    }
    return m;
}

}  // namespace

BacktestResult run_backtest(BacktestConfig config) {
    config.flow.symbol = config.symbol;
    config.mm.symbol = config.symbol;
    if (config.hedge.enabled && config.fair_source != FairValueSource::Optlib) {
        throw std::invalid_argument("delta hedging needs FairValueSource::Optlib: only optlib gives a delta");
    }
    if (config.mm_vol < 0.0) throw std::invalid_argument("mm_vol must not be negative");
    if (config.mm_vol > 0.0 && config.fair_source != FairValueSource::Optlib) {
        throw std::invalid_argument("mm_vol needs FairValueSource::Optlib: only optlib prices with a vol");
    }
    if (config.vol_estimator.enabled && config.fair_source != FairValueSource::Optlib) {
        throw std::invalid_argument("vol estimation needs FairValueSource::Optlib: only optlib gives implied vols");
    }
    const Timestamp end = config.start + config.duration;

    ManualClock clock{config.start};
    SimVenue venue{clock};
    venue.list_symbol(config.symbol);

    // The market's fair value: the simulated traders trade around it, and the market
    // maker's fills and final position are valued with it.
    Model market = make_model(config, config.pricing.vol);
    // The market maker's own model, when its vol differs from the market's or it estimates
    // vol (then its model's vol changes, and the market's must not).
    Model own;
    const double mm_start_vol = config.mm_vol > 0.0 ? config.mm_vol : config.pricing.vol;
    if (config.mm_vol > 0.0 || config.vol_estimator.enabled) own = make_model(config, mm_start_vol);
    // What the informed traders see: the same market, asked about the future.
    Model ahead;
    if (config.flow.informed_share > 0.0) ahead = make_model(config, config.pricing.vol);

    const Model& mm_model = own.fair ? own : market;
    std::unique_ptr<DeltaHedger> hedger;  // hedges with the market maker's own delta
    if (config.hedge.enabled) {
        hedger = std::make_unique<DeltaHedger>(config.hedge, mm_model.spot_at, mm_model.delta_at);
    }

    SimpleMarketMaker mm{config.mm, venue, *mm_model.fair, market.fair.get()};
    venue.set_listener(&mm);

    // Vol estimation: each mid of other traders' quotes becomes an implied-vol reading; the
    // running estimate is what the market maker prices (and hedges) with from then on.
    std::optional<VolEstimator> estimator;
    if (config.vol_estimator.enabled) {
        estimator.emplace(config.vol_estimator, mm_start_vol);
        mm.on_market_quote([&own, &estimator](Timestamp t, Price bid, Price ask) {
            const double mid = static_cast<double>(bid + ask) / 2.0 / kTicksPerDollar;
            if (const auto iv = own.implied(mid, t); iv && estimator->add(*iv)) own.set_vol(estimator->vol());
        });
        venue.subscribe(config.symbol);
    }
    OrderFlowGenerator flow{config.flow, venue, *market.fair, config.start, ahead.fair.get()};

    BacktestResult result;
    result.start_theo = market.fair->fair_value(config.start);
    result.mm_start_theo = mm_model.fair->fair_value(config.start);
    if (mm_model.vol) result.mm_start_vol = mm_model.vol();
    if (market.spot_at) result.start_spot = market.spot_at(config.start);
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
    result.final_theo = market.fair->fair_value(end);
    if (market.spot_at) result.final_spot = market.spot_at(end);
    result.final_position = mm.position();
    if (mm_model.vol) result.mm_final_vol = mm_model.vol();
    if (estimator) result.vol_readings = estimator->samples();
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