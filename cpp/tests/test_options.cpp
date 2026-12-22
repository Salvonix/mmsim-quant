#include <doctest/doctest.h>

#include <cmath>
#include <stdexcept>
#include <vector>

#include "mmsim/backtest/backtest.hpp"
#include "mmsim/core/options.hpp"
#include "mmsim/sim/spot_path.hpp"

using namespace mmsim;
using namespace std::chrono;
using namespace std::chrono_literals;

namespace {

Timestamp utc(year_month_day d, hours h, minutes m = 0min) { return Timestamp{sys_days{d} + h + m}; }

}  // namespace

TEST_CASE("parse_occ reads root, expiry, right and strike") {
    auto c = parse_occ("SPY261218C00600000");
    REQUIRE(c.has_value());
    CHECK(c->underlying == "SPY");
    CHECK(c->expiry == year{2026} / 12 / 18);
    CHECK(c->right == OptionRight::Call);
    CHECK(c->strike == 600.0);

    auto p = parse_occ("SPXW270115P05995500");
    REQUIRE(p.has_value());
    CHECK(p->underlying == "SPXW");
    CHECK(p->expiry == year{2027} / 1 / 15);
    CHECK(p->right == OptionRight::Put);
    CHECK(p->strike == 5995.5);
}

TEST_CASE("parse_occ rejects malformed symbols") {
    CHECK_FALSE(parse_occ("SPY").has_value());
    CHECK_FALSE(parse_occ("261218C00600000").has_value());         // no root
    CHECK_FALSE(parse_occ("TOOLONGR261218C00600000").has_value());  // root over 6 chars
    CHECK_FALSE(parse_occ("SPY261218X00600000").has_value());       // neither C nor P
    CHECK_FALSE(parse_occ("SPY261318C00600000").has_value());       // month 13
    CHECK_FALSE(parse_occ("SPY261218C0060000A").has_value());       // strike not digits
}

TEST_CASE("expiry_close is 16:00 New York, with daylight saving time") {
    CHECK(expiry_close(year{2026} / 12 / 18) == utc(year{2026} / 12 / 18, 21h));  // winter, UTC-5
    CHECK(expiry_close(year{2026} / 7 / 17) == utc(year{2026} / 7 / 17, 20h));    // summer, UTC-4
    // 2026: summer time from Sunday March 8 to Sunday November 1.
    CHECK(expiry_close(year{2026} / 3 / 6) == utc(year{2026} / 3 / 6, 21h));
    CHECK(expiry_close(year{2026} / 3 / 9) == utc(year{2026} / 3 / 9, 20h));
    CHECK(expiry_close(year{2026} / 10 / 30) == utc(year{2026} / 10 / 30, 20h));
    CHECK(expiry_close(year{2026} / 11 / 2) == utc(year{2026} / 11 / 2, 21h));
}

TEST_CASE("years_between counts calendar time in 365-day years") {
    const Timestamp t0 = utc(year{2026} / 12 / 14, 14h, 30min);
    CHECK(years_between(t0, t0 + 24h) == doctest::Approx(1.0 / 365.0));
    CHECK(years_between(t0, t0 + 365 * 24h) == doctest::Approx(1.0));
    CHECK(years_between(t0 + 1h, t0) < 0.0);
}

TEST_CASE("GBM spot path: deterministic, positive, and the right size of moves") {
    const Timestamp t0 = utc(year{2026} / 12 / 14, 14h, 30min);

    SUBCASE("zero vol never moves") {
        GbmSpotPath p{600.0, t0, 1s, 0.0, 1};
        CHECK(p.spot(t0 + 390min) == doctest::Approx(600.0));
    }
    SUBCASE("same seed, same path; time going backwards keeps the current value") {
        GbmSpotPath a{600.0, t0, 1s, 0.15, 7};
        GbmSpotPath b{600.0, t0, 1s, 0.15, 7};
        const double a1 = a.spot(t0 + 60min);
        CHECK(a1 == b.spot(t0 + 60min));
        CHECK(a1 != 600.0);
        CHECK(a.spot(t0 + 1min) == a1);
    }

    SUBCASE("the price at a time does not depend on which times were asked before") {
        GbmSpotPath often{600.0, t0, 1s, 0.15, 3};
        GbmSpotPath rarely{600.0, t0, 1s, 0.15, 3};
        for (int k = 1; k <= 3600; k += 7) (void)often.spot(t0 + std::chrono::seconds{k});
        CHECK(often.spot(t0 + 1h) == rarely.spot(t0 + 1h));
    }
    
    SUBCASE("a 15% vol moves about 15%/sqrt(252) over one session") {
        // Standard deviation of the session's log return over many seeds: ~0.00945.
        std::vector<double> r;
        for (std::uint64_t seed = 1; seed <= 400; ++seed) {
            GbmSpotPath p{600.0, t0, 1min, 0.15, seed};
            const double s = p.spot(t0 + 390min);
            CHECK(s > 0.0);
            r.push_back(std::log(s / 600.0));
        }
        double mean = 0.0, var = 0.0;
        for (double x : r) mean += x;
        mean /= static_cast<double>(r.size());
        for (double x : r) var += (x - mean) * (x - mean);
        const double sd = std::sqrt(var / static_cast<double>(r.size() - 1));
        CHECK(sd > 0.0080);
        CHECK(sd < 0.0110);
        CHECK(std::abs(mean) < 0.002);
    }
}


#ifndef MMSIM_WITH_OPTLIB
TEST_CASE("an optlib backtest without optlib says how to enable it") {
    BacktestConfig c;
    c.fair_source = FairValueSource::Optlib;
    CHECK_THROWS_AS(run_backtest(c), std::invalid_argument);
}
#endif