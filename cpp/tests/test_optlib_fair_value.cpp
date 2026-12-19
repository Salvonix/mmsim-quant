#include <doctest/doctest.h>

#ifdef MMSIM_WITH_OPTLIB

#include <cmath>
#include <stdexcept>

#include <optlib/black_scholes.hpp>

#include "mmsim/backtest/backtest.hpp"
#include "mmsim/sim/optlib_fair_value.hpp"

using namespace mmsim;
using namespace std::chrono;
using namespace std::chrono_literals;

namespace {

// Monday 09:30 New York; the SPY 600 options expire Friday at 16:00 New York.
const Timestamp kOpen{sys_days{year{2026} / 12 / 14} + 14h + 30min};
const Timestamp kExpiry{sys_days{year{2026} / 12 / 18} + 21h};

// A spot price the test sets by hand. The fair value reprices only when time moves, so each
// change of spot comes with a later time.
class ManualSpot final : public SpotPath {
public:
    explicit ManualSpot(double s) : s_(s) {}
    void set(double s) { s_ = s; }
    double spot(Timestamp) override { return s_; }

private:
    double s_;
};

OptionContract contract(const char* occ) {
    auto c = parse_occ(occ);
    REQUIRE(c.has_value());
    return *c;
}

}  // namespace

TEST_CASE("the fair value is optlib's Black-Scholes price, in ticks") {
    ManualSpot spot{600.0};
    PricingInputs in;
    OptlibFairValue fv{contract("SPY261218C00600000"), in, spot};

    const double T = years_between(kOpen, kExpiry);
    CHECK(fv.years_to_expiry(kOpen) == doctest::Approx(T));
    const optlib::PricingResult bs = optlib::bs_price(
        {optlib::OptionType::Call, optlib::ExerciseStyle::European, 600.0, T},
        {600.0, in.rate, in.dividend_yield, in.vol});
    CHECK(fv.theo(kOpen) == doctest::Approx(bs.price));
    CHECK(fv.fair_value(kOpen) == std::llround(bs.price * 100));
    CHECK(fv.greeks(kOpen).delta == doctest::Approx(bs.greeks.delta));

    // About $3.90 for an at-the-money SPY call with 4 days and 7 hours left at 15% vol.
    CHECK(fv.fair_value(kOpen) > 350);
    CHECK(fv.fair_value(kOpen) < 430);
    CHECK(fv.greeks(kOpen).delta == doctest::Approx(0.5).epsilon(0.05));
}

TEST_CASE("with SPY still, the option loses time value as the day passes") {
    ManualSpot spot{600.0};
    OptlibFairValue fv{contract("SPY261218C00600000"), {}, spot};
    const Price open = fv.fair_value(kOpen);
    const Price midday = fv.fair_value(kOpen + 3h);
    const Price close = fv.fair_value(kOpen + 390min);
    CHECK(midday < open);
    CHECK(close < midday);
    CHECK(fv.greeks(kOpen + 390min).theta < 0.0);
}

TEST_CASE("when SPY moves, the theo moves by about delta") {
    ManualSpot spot{600.0};
    OptlibFairValue fv{contract("SPY261218C00600000"), {}, spot};
    const double before = fv.theo(kOpen);
    const optlib::Greeks g = fv.greeks(kOpen);

    spot.set(601.0);
    const double after = fv.theo(kOpen + 1ns);
    // Taylor: change = delta x 1 + gamma / 2 x 1^2 (+ a nanosecond of theta, negligible).
    CHECK(after - before == doctest::Approx(g.delta + 0.5 * g.gamma).epsilon(0.02));

    spot.set(590.0);
    CHECK(fv.theo(kOpen + 2ns) < before);
}

TEST_CASE("calls and puts satisfy put-call parity") {
    ManualSpot spot{603.0};
    PricingInputs in;
    OptlibFairValue call{contract("SPY261218C00600000"), in, spot};
    OptlibFairValue put{contract("SPY261218P00600000"), in, spot};
    const double T = call.years_to_expiry(kOpen);
    const double parity = 603.0 * std::exp(-in.dividend_yield * T) - 600.0 * std::exp(-in.rate * T);
    CHECK(call.theo(kOpen) - put.theo(kOpen) == doctest::Approx(parity).epsilon(1e-9));
    CHECK(put.greeks(kOpen).delta < 0.0);
}

TEST_CASE("after the expiry close the option is worth its intrinsic value") {
    ManualSpot spot{610.0};
    OptlibFairValue call{contract("SPY261218C00600000"), {}, spot};
    OptlibFairValue put{contract("SPY261218P00600000"), {}, spot};
    CHECK(call.fair_value(kExpiry) == 1000);  // $10.00
    CHECK(call.greeks(kExpiry).delta == 1.0);
    CHECK(put.theo(kExpiry) == 0.0);
    CHECK(put.fair_value(kExpiry) == 1);      // never below one tick
    CHECK(put.greeks(kExpiry).delta == 0.0);
}

TEST_CASE("an earlier time keeps the current value") {
    ManualSpot spot{600.0};
    OptlibFairValue fv{contract("SPY261218C00600000"), {}, spot};
    const Price later = fv.fair_value(kOpen + 2h);
    CHECK(fv.fair_value(kOpen) == later);
}

TEST_CASE("a backtest with optlib: SPY moves, the option follows, P&L adds up") {
    BacktestConfig c;
    c.fair_source = FairValueSource::Optlib;
    c.duration = 60min;
    const BacktestResult r = run_backtest(c);
    CHECK(r.start_spot == 600.0);
    CHECK(r.final_spot != 600.0);
    CHECK(r.final_spot > 570.0);
    CHECK(r.final_spot < 630.0);
    CHECK(r.start_theo > 350);
    CHECK(r.start_theo < 430);
    CHECK(r.mm.fills > 0);
    CHECK(r.total_pnl == r.edge_pnl + r.inventory_pnl);
    CHECK(r.total_pnl == r.cash + r.final_position * r.final_theo);

    const BacktestResult again = run_backtest(c);
    CHECK(again.total_pnl == r.total_pnl);
    CHECK(again.final_spot == r.final_spot);
}

TEST_CASE("an optlib backtest needs an OCC option symbol") {
    BacktestConfig c;
    c.fair_source = FairValueSource::Optlib;
    c.symbol = "SPY";
    CHECK_THROWS_AS(run_backtest(c), std::invalid_argument);
}

#endif  // MMSIM_WITH_OPTLIB