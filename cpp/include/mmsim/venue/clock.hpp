#pragma once

#include <chrono>

#include "mmsim/core/types.hpp"

namespace mmsim {

// Where "now" comes from. Backtests use a ManualClock that the simulator moves forward;
// live trading uses the SystemClock. Strategy code only ever asks a Clock.
class Clock {
public:
    virtual ~Clock() = default;
    virtual Timestamp now() const = 0;
};

class SystemClock final : public Clock {
public:
    Timestamp now() const override {
        return std::chrono::time_point_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now());
    }
};

class ManualClock final : public Clock {
public:
    explicit ManualClock(Timestamp start = Timestamp{}) : now_(start) {}
    Timestamp now() const override { return now_; }
    void set(Timestamp t) { now_ = t; }
    void advance(std::chrono::nanoseconds dt) { now_ += dt; }

private:
    Timestamp now_;
};

}  // namespace mmsim