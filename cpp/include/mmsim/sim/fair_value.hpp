#pragma once

#include <chrono>
#include <cstdint>
#include <random>

#include "mmsim/core/types.hpp"

namespace mmsim {

// What an instrument is "really" worth at a given time. Simulated traders quote around it.
//
// Version 1 is a random walk, enough to exercise the simulator. A later version will
// price the option with optlib from recorded SPY data; the order-flow generator only
// sees this interface, so it will not change.
class FairValueModel {
public:
    virtual ~FairValueModel() = default;

    // Times must not go backwards: a call with an earlier time returns the current value.
    virtual Price fair_value(Timestamp t) = 0;
};

// Holds one price forever. Useful in tests.
class ConstantFairValue final : public FairValueModel {
public:
    explicit ConstantFairValue(Price value) : value_(value) {}
    Price fair_value(Timestamp) override { return value_; }

private:
    Price value_;
};

// Every `step` of simulated time, moves one tick down, stays, or moves one tick up,
// with equal chance, never going below `floor`. Deterministic for a given seed.
class RandomWalkFairValue final : public FairValueModel {
public:
    RandomWalkFairValue(Price start, Timestamp start_time, std::chrono::nanoseconds step,
                        std::uint64_t seed, Price floor = 1)
        : value_(start), last_(start_time), step_(step), floor_(floor), rng_(seed) {}

    Price fair_value(Timestamp t) override {
        std::uniform_int_distribution<int> move(-1, 1);
        while (last_ + step_ <= t) {
            last_ += step_;
            value_ += move(rng_);
            if (value_ < floor_) value_ = floor_;
        }
        return value_;
    }

private:
    Price value_;
    Timestamp last_;
    std::chrono::nanoseconds step_;
    Price floor_;
    std::mt19937_64 rng_;
};

}  // namespace mmsim