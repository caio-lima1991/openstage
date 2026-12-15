// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>

namespace openstage {

/**
 * One-pole exponential smoother for per-sample parameter changes.
 *
 * The coefficient is derived from a time constant in milliseconds:
 *   coeff = 1 - exp(-1 / (sample_rate * time_ms / 1000))
 *
 * next() is allocation-free and lock-free, making it safe for the audio
 * callback. Denormals are flushed to zero to avoid CPU slowdowns.
 */
class ParamSmoother {
public:
    ParamSmoother() noexcept = default;

    ParamSmoother(float initial, double sample_rate, double time_ms) noexcept {
        configure(sample_rate, time_ms);
        reset(initial);
    }

    static float coefficient_for(double sample_rate, double time_ms) noexcept {
        if (!(sample_rate > 0.0) || !(time_ms > 0.0)) {
            return 1.0f;
        }
        const double samples = sample_rate * time_ms * 0.001;
        if (samples <= 1.0) {
            return 1.0f;
        }
        return static_cast<float>(1.0 - std::exp(-1.0 / samples));
    }

    void configure(double sample_rate, double time_ms) noexcept {
        coeff_ = coefficient_for(sample_rate, time_ms);
    }

    void set_coefficient(float coeff) noexcept {
        coeff_ = std::clamp(coeff, 0.0f, 1.0f);
    }

    void reset(float value) noexcept {
        current_ = value;
        target_ = value;
    }

    void set_target(float target) noexcept { target_ = target; }

    float target() const noexcept { return target_; }
    float current() const noexcept { return current_; }
    float coefficient() const noexcept { return coeff_; }

    bool is_smoothing() const noexcept {
        return std::fabs(target_ - current_) > 1.0e-7f;
    }

    /** Advance one sample and return the smoothed value. */
    float next() noexcept {
        current_ += coeff_ * (target_ - current_);
        if (std::fabs(current_) < 1.0e-20f) {
            current_ = 0.0f;
        }
        return current_;
    }

private:
    float current_{0.0f};
    float target_{0.0f};
    float coeff_{1.0f};
};

} // namespace openstage
