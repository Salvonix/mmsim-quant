#pragma once

#include <algorithm>
#include <cstddef>
#include <stdexcept>

namespace mmsim {

struct VolEstimatorConfig {
    bool enabled = false;
    // Weight of each new reading in the running average (exponentially weighted): the estimate
    // mostly reflects the last 1/weight readings. Readings come several times a second and
    // neighbouring ones are nearly the same, so 0.001 (the last ~1000, a few minutes) is
    // steady enough to quote with, yet corrects a 1-point vol error early in the session.
    // mmsim_vol_sweep compares weights: 0.02 makes the theo jumpy and costs ~40% of the edge.
    double weight = 0.001;
    // Readings outside this range are ignored as nonsense (a quote far from fair value can
    // imply 0.1% or 300% vol).
    double min_vol = 0.02;
    double max_vol = 2.0;
};

// The market maker's running estimate of the vol the market is pricing at.
//
// Each reading is the implied vol of a market price (the mid of other traders' best bid
// and ask, turned into a vol with optlib's implied_vol). One reading is noisy: the mid moves
// a few ticks at random. Averaging many of them gives a steady estimate, which the market
// maker then prices with. A wrong starting vol is corrected after a few dozen readings.
class VolEstimator {
public:
    VolEstimator(VolEstimatorConfig config, double start_vol) : config_(config), vol_(start_vol) {
        if (config_.weight <= 0.0 || config_.weight > 1.0) throw std::invalid_argument("weight must be in (0, 1]");
        if (config_.min_vol <= 0.0 || config_.max_vol <= config_.min_vol) {
            throw std::invalid_argument("need 0 < min_vol < max_vol");
        }
        if (!(start_vol > 0.0)) throw std::invalid_argument("start_vol must be positive");
    }

    // Adds one implied-vol reading. Returns false (and ignores it) when out of range.
    bool add(double implied) {
        if (!(implied >= config_.min_vol && implied <= config_.max_vol)) {
            ++rejected_;
            return false;
        }
        vol_ += config_.weight * (implied - vol_);
        ++samples_;
        return true;
    }

    double vol() const noexcept { return vol_; }
    std::size_t samples() const noexcept { return samples_; }
    std::size_t rejected() const noexcept { return rejected_; }

private:
    VolEstimatorConfig config_;
    double vol_;
    std::size_t samples_ = 0;
    std::size_t rejected_ = 0;
};

}  // namespace mmsim