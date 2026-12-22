// mmsim._core: the C++ simulator, callable from Python.
//
// Exposes the backtest configuration, run_backtest and its results. Durations are in seconds
// (floats) on the Python side; the event log comes back as columns of numpy arrays, ready for
// pandas.DataFrame. The friendlier interface is python/mmsim/sim.py, built on this module.

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "mmsim/backtest/backtest.hpp"
#include "mmsim/version.hpp"

namespace py = pybind11;
using namespace mmsim;

namespace {

double to_seconds(std::chrono::nanoseconds d) { return std::chrono::duration<double>(d).count(); }

std::chrono::nanoseconds from_seconds(double s) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double>(s));
}

// A read/write property in seconds over a std::chrono::nanoseconds member.
template <class Class, class Owner>
void seconds_property(py::class_<Owner>& cls, const char* name, std::chrono::nanoseconds Class::*member,
                      const char* doc) {
    cls.def_property(
        name, [member](const Owner& o) { return to_seconds(o.*member); },
        [member](Owner& o, double s) { o.*member = from_seconds(s); }, doc);
}

template <class T>
py::array_t<T> to_array(const std::vector<T>& v) {
    py::array_t<T> a(static_cast<py::ssize_t>(v.size()));
    std::copy(v.begin(), v.end(), a.mutable_data());
    return a;
}

// The samples as columns: {"seconds": array, "spot": array, ...}. A missing quote is NaN.
py::dict samples_columns(const BacktestResult& r, Timestamp start) {
    const std::size_t n = r.samples.size();
    std::vector<double> seconds(n), spot(n), mm_vol(n), bid(n), ask(n), hedge_shares(n), pnl(n), edge(n), delta(n),
        gamma(n), theta(n), other(n), ticks(n), hedge_move(n), hedge_cost(n);
    std::vector<std::int64_t> fair(n), mm_theo(n), position(n), fills(n);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (std::size_t i = 0; i < n; ++i) {
        const SessionSample& s = r.samples[i];
        seconds[i] = seconds_since(start, s.t);
        spot[i] = s.spot;
        fair[i] = s.fair;
        mm_theo[i] = s.mm_theo;
        mm_vol[i] = s.mm_vol;
        bid[i] = s.bid ? static_cast<double>(*s.bid) : nan;
        ask[i] = s.ask ? static_cast<double>(*s.ask) : nan;
        position[i] = s.position;
        hedge_shares[i] = s.hedge_shares;
        fills[i] = static_cast<std::int64_t>(s.fills);
        pnl[i] = s.pnl;
        edge[i] = s.edge;
        delta[i] = s.delta;
        gamma[i] = s.gamma;
        theta[i] = s.theta;
        other[i] = s.other;
        ticks[i] = s.ticks;
        hedge_move[i] = s.hedge_move;
        hedge_cost[i] = s.hedge_cost;
    }
    py::dict d;
    d["seconds"] = to_array(seconds);
    d["spot"] = to_array(spot);
    d["fair"] = to_array(fair);
    d["mm_theo"] = to_array(mm_theo);
    d["mm_vol"] = to_array(mm_vol);
    d["bid"] = to_array(bid);
    d["ask"] = to_array(ask);
    d["position"] = to_array(position);
    d["hedge_shares"] = to_array(hedge_shares);
    d["fills"] = to_array(fills);
    d["pnl"] = to_array(pnl);
    d["edge"] = to_array(edge);
    d["delta"] = to_array(delta);
    d["gamma"] = to_array(gamma);
    d["theta"] = to_array(theta);
    d["other"] = to_array(other);
    d["ticks"] = to_array(ticks);
    d["hedge_move"] = to_array(hedge_move);
    d["hedge_cost"] = to_array(hedge_cost);
    return d;
}

// The fills as columns; side is +1 (the market maker bought) or -1 (sold).
py::dict fills_columns(const BacktestResult& r, Timestamp start) {
    const std::size_t n = r.fill_log.size();
    std::vector<double> seconds(n);
    std::vector<std::int64_t> side(n), price(n), qty(n), fair(n), position(n);
    for (std::size_t i = 0; i < n; ++i) {
        const FillRecord& f = r.fill_log[i];
        seconds[i] = seconds_since(start, f.t);
        side[i] = f.side == Side::Buy ? 1 : -1;
        price[i] = f.price;
        qty[i] = f.qty;
        fair[i] = f.fair;
        position[i] = f.position;
    }
    py::dict d;
    d["seconds"] = to_array(seconds);
    d["side"] = to_array(side);
    d["price"] = to_array(price);
    d["qty"] = to_array(qty);
    d["fair"] = to_array(fair);
    d["position"] = to_array(position);
    return d;
}

}  // namespace

PYBIND11_MODULE(_core, m) {
    m.doc() = "mmsim C++ core: run simulated market-making sessions";
    m.attr("__version__") = std::string{version()};
#ifdef MMSIM_WITH_OPTLIB
    m.attr("with_optlib") = true;
#else
    m.attr("with_optlib") = false;
#endif

    py::enum_<FairValueSource>(m, "FairValueSource")
        .value("RandomWalk", FairValueSource::RandomWalk)
        .value("Constant", FairValueSource::Constant)
        .value("Optlib", FairValueSource::Optlib);

    py::class_<PricingInputs>(m, "PricingInputs")
        .def(py::init<>())
        .def_readwrite("rate", &PricingInputs::rate)
        .def_readwrite("dividend_yield", &PricingInputs::dividend_yield)
        .def_readwrite("vol", &PricingInputs::vol);

    py::class_<OrderFlowConfig> flow(m, "OrderFlowConfig");
    flow.def(py::init<>())
        .def_readwrite("events_per_second", &OrderFlowConfig::events_per_second)
        .def_readwrite("cancel_share", &OrderFlowConfig::cancel_share)
        .def_readwrite("aggressive_share", &OrderFlowConfig::aggressive_share)
        .def_readwrite("passive_min_offset", &OrderFlowConfig::passive_min_offset)
        .def_readwrite("passive_max_offset", &OrderFlowConfig::passive_max_offset)
        .def_readwrite("aggressive_reach", &OrderFlowConfig::aggressive_reach)
        .def_readwrite("min_qty", &OrderFlowConfig::min_qty)
        .def_readwrite("max_qty", &OrderFlowConfig::max_qty)
        .def_readwrite("informed_share", &OrderFlowConfig::informed_share)
        .def_readwrite("seed", &OrderFlowConfig::seed);
    seconds_property(flow, "informed_horizon", &OrderFlowConfig::informed_horizon,
                     "How far ahead informed traders see the fair value, in seconds");

    py::class_<MarketMakerConfig>(m, "MarketMakerConfig")
        .def(py::init<>())
        .def_readwrite("half_spread", &MarketMakerConfig::half_spread)
        .def_readwrite("quote_qty", &MarketMakerConfig::quote_qty)
        .def_readwrite("max_position", &MarketMakerConfig::max_position)
        .def_readwrite("skew_per_contract", &MarketMakerConfig::skew_per_contract);

    py::class_<HedgeConfig>(m, "HedgeConfig")
        .def(py::init<>())
        .def_readwrite("enabled", &HedgeConfig::enabled)
        .def_readwrite("band_shares", &HedgeConfig::band_shares)
        .def_readwrite("half_spread", &HedgeConfig::half_spread);

    py::class_<VolEstimatorConfig>(m, "VolEstimatorConfig")
        .def(py::init<>())
        .def_readwrite("enabled", &VolEstimatorConfig::enabled)
        .def_readwrite("weight", &VolEstimatorConfig::weight)
        .def_readwrite("min_vol", &VolEstimatorConfig::min_vol)
        .def_readwrite("max_vol", &VolEstimatorConfig::max_vol);

    py::class_<BacktestConfig> cfg(m, "BacktestConfig");
    cfg.def(py::init<>())
        .def_readwrite("symbol", &BacktestConfig::symbol)
        .def_readwrite("fair_source", &BacktestConfig::fair_source)
        .def_readwrite("fair_seed", &BacktestConfig::fair_seed)
        .def_readwrite("start_price", &BacktestConfig::start_price)
        .def_readwrite("spot_start", &BacktestConfig::spot_start)
        .def_readwrite("spot_vol", &BacktestConfig::spot_vol)
        .def_readwrite("pricing", &BacktestConfig::pricing)
        .def_readwrite("mm_vol", &BacktestConfig::mm_vol)
        .def_readwrite("vol_estimator", &BacktestConfig::vol_estimator)
        .def_readwrite("hedge", &BacktestConfig::hedge)
        .def_readwrite("flow", &BacktestConfig::flow)
        .def_readwrite("mm", &BacktestConfig::mm)
        .def_property(
            "start_unix", [](const BacktestConfig& c) { return to_seconds(c.start.time_since_epoch()); },
            [](BacktestConfig& c, double s) { c.start = Timestamp{from_seconds(s)}; },
            "Session start, seconds since 1970-01-01 UTC");
    seconds_property(cfg, "duration", &BacktestConfig::duration, "Session length in seconds (default 6h30)");
    seconds_property(cfg, "fair_step", &BacktestConfig::fair_step, "Seconds between fair value / SPY steps");
    seconds_property(cfg, "markout_horizon", &BacktestConfig::markout_horizon, "Markout horizon in seconds");
    seconds_property(cfg, "record_every", &BacktestConfig::record_every,
                     "Event log interval in seconds; 0 = no event log");

    py::class_<OrderFlowStats>(m, "OrderFlowStats")
        .def_readonly("passive", &OrderFlowStats::passive)
        .def_readonly("aggressive", &OrderFlowStats::aggressive)
        .def_readonly("informed", &OrderFlowStats::informed)
        .def_readonly("cancels", &OrderFlowStats::cancels)
        .def_readonly("executions", &OrderFlowStats::executions);

    py::class_<MarketMakerStats>(m, "MarketMakerStats")
        .def_readonly("orders_sent", &MarketMakerStats::orders_sent)
        .def_readonly("modifies", &MarketMakerStats::modifies)
        .def_readonly("cancels", &MarketMakerStats::cancels)
        .def_readonly("rejects", &MarketMakerStats::rejects)
        .def_readonly("fills", &MarketMakerStats::fills)
        .def_readonly("volume", &MarketMakerStats::volume)
        .def_readonly("max_abs_position", &MarketMakerStats::max_abs_position)
        .def_property_readonly("mean_abs_position", &MarketMakerStats::mean_abs_position);

    py::class_<HedgeStats>(m, "HedgeStats")
        .def_readonly("trades", &HedgeStats::trades)
        .def_readonly("shares_traded", &HedgeStats::shares_traded)
        .def_readonly("cost", &HedgeStats::cost);

    py::class_<PnlAttribution>(m, "PnlAttribution")
        .def_readonly("available", &PnlAttribution::available)
        .def_readonly("edge", &PnlAttribution::edge)
        .def_readonly("delta", &PnlAttribution::delta)
        .def_readonly("gamma", &PnlAttribution::gamma)
        .def_readonly("theta", &PnlAttribution::theta)
        .def_readonly("other", &PnlAttribution::other)
        .def_readonly("ticks", &PnlAttribution::ticks)
        .def_readonly("hedge_move", &PnlAttribution::hedge_move)
        .def_readonly("hedge_cost", &PnlAttribution::hedge_cost)
        .def_readonly("markout", &PnlAttribution::markout)
        .def_readonly("intervals", &PnlAttribution::intervals)
        .def("options", &PnlAttribution::options)
        .def("total", &PnlAttribution::total);

    py::class_<BacktestResult>(m, "BacktestResult")
        .def_readonly("flow", &BacktestResult::flow)
        .def_readonly("mm", &BacktestResult::mm)
        .def_readonly("start_theo", &BacktestResult::start_theo)
        .def_readonly("mm_start_theo", &BacktestResult::mm_start_theo)
        .def_readonly("mm_start_vol", &BacktestResult::mm_start_vol)
        .def_readonly("mm_final_vol", &BacktestResult::mm_final_vol)
        .def_readonly("vol_readings", &BacktestResult::vol_readings)
        .def_readonly("start_spot", &BacktestResult::start_spot)
        .def_readonly("final_spot", &BacktestResult::final_spot)
        .def_readonly("final_theo", &BacktestResult::final_theo)
        .def_readonly("final_position", &BacktestResult::final_position)
        .def_readonly("cash", &BacktestResult::cash)
        .def_readonly("total_pnl", &BacktestResult::total_pnl)
        .def_readonly("edge_pnl", &BacktestResult::edge_pnl)
        .def_readonly("inventory_pnl", &BacktestResult::inventory_pnl)
        .def_readonly("hedge", &BacktestResult::hedge)
        .def_readonly("final_hedge_shares", &BacktestResult::final_hedge_shares)
        .def_readonly("hedge_pnl", &BacktestResult::hedge_pnl)
        .def_readonly("total_pnl_hedged", &BacktestResult::total_pnl_hedged)
        .def_readonly("attribution", &BacktestResult::attribution)
        .def_property_readonly("sample_count", [](const BacktestResult& r) { return r.samples.size(); })
        .def_property_readonly("fill_count", [](const BacktestResult& r) { return r.fill_log.size(); });

    m.def(
        "run_backtest",
        [](const BacktestConfig& config) {
            BacktestResult r;
            {
                py::gil_scoped_release release;  // other Python threads may run meanwhile
                r = run_backtest(config);
            }
            py::dict samples = samples_columns(r, config.start);
            py::dict fills = fills_columns(r, config.start);
            return py::make_tuple(std::move(r), samples, fills);
        },
        py::arg("config"),
        "Run one session. Returns (result, samples, fills): the BacktestResult and the event log as "
        "two dicts of numpy columns (empty unless config.record_every > 0). An invalid configuration "
        "raises ValueError (pybind11 turns std::invalid_argument into it).");
}