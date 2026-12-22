#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <random>

#include "mmsim/core/types.hpp"

namespace mmsim {

// The underlying's price (SPY, in dollars) over simulated time. An option's fair value is
// computed from it. Later, a version replaying recorded SPY bars will implement the same
// interface.
class SpotPath {
public:
    virtual ~SpotPath() = default;

    // Times must not go backwards: a call with an earlier time returns the current value.
    virtual double spot(Timestamp t) = 0;
};

class ConstantSpot final : public SpotPath {
public:
    explicit ConstantSpot(double value) : value_(value) {}
    double spot(Timestamp) override { return value_; }

private:
    double value_;
};

// Geometric Brownian motion, one step every `step`: S *= exp(-vol^2/2 dt + vol sqrt(dt) Z).
// Zero drift, so the expected price stays where it started.
//
// `vol` is annualized over trading time (252 days of 6h30), the way SPY's volatility is
// quoted, so a 15% vol moves SPY about 15% / sqrt(252), roughly 1%, over one simulated session.
//
// Deterministic for a given seed on one compiler. std::normal_distribution is not specified
// bit for bit, so MSVC and GCC give different paths: tests check sizes, not exact values.
class GbmSpotPath final : public SpotPath {
public:
    static constexpr double kTradingSecondsPerYear = 252.0 * 6.5 * 3600.0;

    GbmSpotPath(double start, Timestamp start_time, std::chrono::nanoseconds step, double vol,
                std::uint64_t seed)
        : value_(start), last_(start_time), step_(step), rng_(seed) {
        const double dt = std::chrono::duration<double>(step).count() / kTradingSecondsPerYear;
        sigma_sqrt_dt_ = vol * std::sqrt(dt);
        drift_ = -0.5 * sigma_sqrt_dt_ * sigma_sqrt_dt_;
    }

    double spot(Timestamp t) override {
        while (last_ + step_ <= t) {
            last_ += step_;
            value_ *= std::exp(drift_ + sigma_sqrt_dt_ * z_(rng_));
        }
        return value_;
    }

private:
    double value_;
    Timestamp last_;
    std::chrono::nanoseconds step_;
    double sigma_sqrt_dt_ = 0.0;
    double drift_ = 0.0;
    std::mt19937_64 rng_;
    // A member, not a local in spot(): normal distributions may keep a spare draw between
    // calls, so a new one per call would make the path depend on how often it is asked.
    std::normal_distribution<double> z_;
};

}  // namespace mmsim