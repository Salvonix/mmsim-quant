#include <doctest/doctest.h>

#ifdef MMSIM_WITH_OPTLIB
#include <optlib/black_scholes.hpp>

TEST_CASE("optlib is linked and prices an at-the-money call") {
    optlib::OptionSpec spec{optlib::OptionType::Call,
                            optlib::ExerciseStyle::European, 100.0, 1.0};
    optlib::MarketData mkt{100.0, 0.0, 0.0, 0.2};
    CHECK(optlib::bs_price(spec, mkt).price == doctest::Approx(7.9656).epsilon(1e-4));
}
#endif