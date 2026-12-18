// SPDX-License-Identifier: GPL-3.0-or-later

#include "fx_rack.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace openstage {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kPiF = 3.14159265358979323846f;
constexpr float kTwoPiF = 6.28318530717958647692f;
constexpr float kActiveEps = 1.0e-5f;
constexpr float kMaxFeedback = 0.95f;
constexpr float kEqLowCrossoverHz = 250.0f;
constexpr float kEqMidCrossoverHz = 4000.0f;
constexpr float kChorusBaseMs = 15.0f;
constexpr float kChorusDepthMs = 8.0f;
constexpr float kReverbInputGain = 0.06f;
constexpr float kReverbDamping = 0.25f;

float clampf(float value, float lo, float hi) noexcept {
    return std::min(std::max(value, lo), hi);
}

} // namespace

// ---------------------------------------------------------------------------
// Small DSP building blocks
// ---------------------------------------------------------------------------

void FxRack::Biquad::set_lowpass(double sample_rate, double cutoff_hz,
                                 double q) noexcept {
    const double nyquist_limit = std::max(sample_rate * 0.45, 1.0e-6);
    const double min_frequency = std::min(1.0, nyquist_limit);
    const double frequency =
        std::clamp(cutoff_hz, min_frequency, nyquist_limit);
    const double quality = std::max(q, 0.1);
    const double w0 = 2.0 * kPi * frequency / sample_rate;
    const double cos_w0 = std::cos(w0);
    const double sin_w0 = std::sin(w0);
    const double alpha = sin_w0 / (2.0 * quality);

    const double a0 = 1.0 + alpha;
    b0 = static_cast<float>(((1.0 - cos_w0) * 0.5) / a0);
    b1 = static_cast<float>((1.0 - cos_w0) / a0);
    b2 = b0;
    a1 = static_cast<float>((-2.0 * cos_w0) / a0);
    a2 = static_cast<float>((1.0 - alpha) / a0);
    reset();
}

float FxRack::Biquad::process(float x) noexcept {
    const float y = b0 * x + z1;
    const float next_z1 = b1 * x - a1 * y + z2;
    const float next_z2 = b2 * x - a2 * y;
    z1 = flush_tiny(next_z1);
    z2 = flush_tiny(next_z2);
    return flush_tiny(y);
}

void FxRack::CombFilter::allocate(std::size_t length) {
    buffer.assign(std::max<std::size_t>(length, 1), 0.0f);
    index = 0;
    filter_store = 0.0f;
}

void FxRack::CombFilter::reset() noexcept {
    std::fill(buffer.begin(), buffer.end(), 0.0f);
    index = 0;
    filter_store = 0.0f;
}

float FxRack::CombFilter::process(float input, float feedback,
                                  float damping) noexcept {
    if (buffer.empty()) {
        return 0.0f;
    }
    const float output = buffer[index];
    filter_store = flush_tiny(output * (1.0f - damping) +
                              filter_store * damping);
    const float value = soft_limit(input + filter_store * feedback);
    buffer[index] = flush_tiny(value);
    ++index;
    if (static_cast<std::size_t>(index) >= buffer.size()) {
        index = 0;
    }
    return output;
}

void FxRack::AllpassFilter::allocate(std::size_t length) {
    buffer.assign(std::max<std::size_t>(length, 1), 0.0f);
    index = 0;
}

void FxRack::AllpassFilter::reset() noexcept {
    std::fill(buffer.begin(), buffer.end(), 0.0f);
    index = 0;
}

float FxRack::AllpassFilter::process(float input, float feedback) noexcept {
    if (buffer.empty()) {
        return input;
    }
    const float buffered = buffer[index];
    const float output = -input + buffered;
    buffer[index] = flush_tiny(input + buffered * feedback);
    ++index;
    if (static_cast<std::size_t>(index) >= buffer.size()) {
        index = 0;
    }
    return output;
}

float FxRack::flush_tiny(float x) noexcept {
    return std::fabs(x) < 1.0e-20f ? 0.0f : x;
}

float FxRack::fast_tanh(float x) noexcept {
    if (!std::isfinite(x)) {
        return 0.0f;
    }
    if (x >= 3.0f) {
        return 1.0f;
    }
    if (x <= -3.0f) {
        return -1.0f;
    }
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

float FxRack::soft_limit(float x) noexcept {
    if (!std::isfinite(x)) {
        return 0.0f;
    }
    const float magnitude = std::fabs(x);
    if (magnitude <= 0.8f) {
        return x;
    }
    const float limited = 0.8f + 0.2f * fast_tanh((magnitude - 0.8f) * 5.0f);
    return std::copysign(limited, x);
}

float FxRack::db_to_linear(float db) noexcept {
    return std::pow(10.0f, db / 20.0f);
}

float FxRack::advance_smoother(ParamSmoother& smoother) noexcept {
    float value = smoother.next();
    const float target = smoother.target();
    if (std::fabs(value - target) <= 1.0e-5f) {
        if (value != target) {
            smoother.reset(target);
        }
        value = target;
    }
    return value;
}

float FxRack::read_fractional(const std::vector<float>& buffer,
                              std::size_t mask, std::size_t write_index,
                              float delay_samples) noexcept {
    if (buffer.empty()) {
        return 0.0f;
    }
    const float size = static_cast<float>(mask + 1);
    float position = static_cast<float>(write_index) - delay_samples;
    if (position < 0.0f) {
        position += size;
    }
    if (position >= size) {
        position -= size;
    }
    const float base = std::floor(position);
    const std::size_t index0 = static_cast<std::size_t>(base) & mask;
    const std::size_t index1 = (index0 + 1) & mask;
    const float fraction = position - base;
    const float sample0 = buffer[index0];
    const float sample1 = buffer[index1];
    return sample0 + fraction * (sample1 - sample0);
}

// ---------------------------------------------------------------------------
// Construction / reset
// ---------------------------------------------------------------------------

FxRack::FxRack(double sample_rate, uint32_t max_block_size)
    : sample_rate_(sample_rate),
      max_block_size_(max_block_size == 0 ? 1 : max_block_size),
      samples_per_ms_(static_cast<float>(sample_rate * 0.001)) {
    eq_low_gain_.configure(sample_rate, 5.0);
    eq_mid_gain_.configure(sample_rate, 5.0);
    eq_high_gain_.configure(sample_rate, 5.0);
    drive_amount_.configure(sample_rate, 5.0);
    drive_mix_.configure(sample_rate, 5.0);
    mod_rate_.configure(sample_rate, 5.0);
    mod_depth_.configure(sample_rate, 5.0);
    mod_mix_.configure(sample_rate, 5.0);
    delay_time_ms_.configure(sample_rate, 20.0);
    delay_feedback_.configure(sample_rate, 5.0);
    delay_mix_.configure(sample_rate, 5.0);
    reverb_room_.configure(sample_rate, 5.0);
    reverb_decay_.configure(sample_rate, 5.0);
    reverb_mix_.configure(sample_rate, 5.0);

    // Delay line: up to 2 seconds, rounded up to a power of two.
    {
        double desired = std::max(8.0, sample_rate * 2.05);
        std::size_t size = 1;
        while (static_cast<double>(size) < desired) {
            size <<= 1;
        }
        delay_size_ = size;
        delay_mask_ = size - 1;
        delay_left_.assign(size, 0.0f);
        delay_right_.assign(size, 0.0f);
        const double capacity_ms =
            static_cast<double>(size - 2) * 1000.0 / sample_rate;
        max_delay_ms_ =
            static_cast<float>(std::min(2000.0, std::max(1.0, capacity_ms)));
    }

    // Chorus line: enough room for the base delay plus full modulation.
    {
        double desired = std::max(8.0, sample_rate * 0.06 + 8.0);
        std::size_t size = 1;
        while (static_cast<double>(size) < desired) {
            size <<= 1;
        }
        chorus_size_ = size;
        chorus_mask_ = size - 1;
        chorus_left_.assign(size, 0.0f);
        chorus_right_.assign(size, 0.0f);
    }

    // Compact stereo reverb: 6 damped combs and 2 all-passes per channel.
    {
        static constexpr int kCombTunings[kCombCount] = {1116, 1188, 1277,
                                                         1356, 1422, 1491};
        static constexpr int kAllpassTunings[kAllpassCount] = {556, 441};
        const double scale = sample_rate / 44100.0;
        const auto scaled_length = [scale](int tuning) noexcept {
            const double samples =
                static_cast<double>(tuning) * scale;
            const long long rounded = std::llround(samples);
            return static_cast<std::size_t>(rounded > 1 ? rounded : 1);
        };
        for (int index = 0; index < kCombCount; ++index) {
            const auto slot = static_cast<std::size_t>(index);
            const int tuning = kCombTunings[slot];
            reverb_comb_left_[slot].allocate(scaled_length(tuning));
            reverb_comb_right_[slot].allocate(scaled_length(tuning + 23));
        }
        for (int index = 0; index < kAllpassCount; ++index) {
            const auto slot = static_cast<std::size_t>(index);
            const int tuning = kAllpassTunings[slot];
            reverb_allpass_left_[slot].allocate(scaled_length(tuning));
            reverb_allpass_right_[slot].allocate(scaled_length(tuning + 23));
        }
    }

    // Fixed musical crossovers for the 3-band EQ.
    constexpr double kQ = 0.70710678118654752440;
    eq_low_l_.set_lowpass(sample_rate, kEqLowCrossoverHz, kQ);
    eq_low_r_.set_lowpass(sample_rate, kEqLowCrossoverHz, kQ);
    eq_mid_l_.set_lowpass(sample_rate, kEqMidCrossoverHz, kQ);
    eq_mid_r_.set_lowpass(sample_rate, kEqMidCrossoverHz, kQ);

    reset();
}

void FxRack::clear_eq_state() noexcept {
    eq_low_l_.reset();
    eq_low_r_.reset();
    eq_mid_l_.reset();
    eq_mid_r_.reset();
}

void FxRack::clear_mod_state() noexcept {
    std::fill(chorus_left_.begin(), chorus_left_.end(), 0.0f);
    std::fill(chorus_right_.begin(), chorus_right_.end(), 0.0f);
    chorus_index_ = 0;
    phaser_left_.fill(0.0f);
    phaser_right_.fill(0.0f);
    phaser_coeff_ = 0.0f;
    phaser_update_counter_ = 0;
    mod_lfo_phase_ = 0.0f;
}

void FxRack::clear_delay_state() noexcept {
    std::fill(delay_left_.begin(), delay_left_.end(), 0.0f);
    std::fill(delay_right_.begin(), delay_right_.end(), 0.0f);
    delay_index_ = 0;
}

void FxRack::clear_reverb_state() noexcept {
    for (auto& comb : reverb_comb_left_) {
        comb.reset();
    }
    for (auto& comb : reverb_comb_right_) {
        comb.reset();
    }
    for (auto& allpass : reverb_allpass_left_) {
        allpass.reset();
    }
    for (auto& allpass : reverb_allpass_right_) {
        allpass.reset();
    }
}

void FxRack::reset() noexcept {
    clear_eq_state();
    clear_mod_state();
    clear_delay_state();
    clear_reverb_state();

    const bool eq_on = enabled_ && eq_enabled_;
    eq_low_gain_.reset(eq_on ? db_to_linear(eq_low_db_) : 1.0f);
    eq_mid_gain_.reset(eq_on ? db_to_linear(eq_mid_db_) : 1.0f);
    eq_high_gain_.reset(eq_on ? db_to_linear(eq_high_db_) : 1.0f);

    const bool drive_on = enabled_ && drive_enabled_;
    drive_amount_.reset(drive_on ? drive_value_ : 0.0f);
    drive_mix_.reset(drive_on ? drive_mix_value_ : 0.0f);

    mod_rate_.reset(mod_rate_value_);
    mod_depth_.reset(mod_depth_value_);
    mod_mix_.reset((enabled_ && mod_enabled_) ? mod_mix_value_ : 0.0f);

    delay_time_ms_.reset(clampf(delay_time_value_, 1.0f, max_delay_ms_));
    delay_feedback_.reset(clampf(delay_feedback_value_, 0.0f, kMaxFeedback));
    delay_mix_.reset((enabled_ && delay_enabled_) ? delay_mix_value_ : 0.0f);

    reverb_room_.reset(reverb_room_value_);
    reverb_decay_.reset(reverb_decay_value_);
    reverb_mix_.reset((enabled_ && reverb_enabled_) ? reverb_mix_value_ : 0.0f);

    eq_was_active_ = false;
    drive_was_active_ = false;
    mod_was_active_ = false;
    delay_was_active_ = false;
    reverb_was_active_ = false;
}

// ---------------------------------------------------------------------------
// Parameter setters (audio thread safe, allocation-free)
// ---------------------------------------------------------------------------

void FxRack::set_enabled(bool enabled) noexcept {
    enabled_ = enabled;
    update_eq_targets();
    update_drive_targets();
    update_mod_targets();
    update_delay_targets();
    update_reverb_targets();
}

void FxRack::set_eq_enabled(bool enabled) noexcept {
    eq_enabled_ = enabled;
    update_eq_targets();
}

void FxRack::set_eq_low_db(float db) noexcept {
    eq_low_db_ = clampf(db, -18.0f, 18.0f);
    update_eq_targets();
}

void FxRack::set_eq_mid_db(float db) noexcept {
    eq_mid_db_ = clampf(db, -18.0f, 18.0f);
    update_eq_targets();
}

void FxRack::set_eq_high_db(float db) noexcept {
    eq_high_db_ = clampf(db, -18.0f, 18.0f);
    update_eq_targets();
}

void FxRack::set_drive_enabled(bool enabled) noexcept {
    drive_enabled_ = enabled;
    update_drive_targets();
}

void FxRack::set_drive(float drive) noexcept {
    drive_value_ = clampf(drive, 0.0f, 1.0f);
    update_drive_targets();
}

void FxRack::set_drive_mix(float mix) noexcept {
    drive_mix_value_ = clampf(mix, 0.0f, 1.0f);
    update_drive_targets();
}

void FxRack::set_mod_enabled(bool enabled) noexcept {
    mod_enabled_ = enabled;
    update_mod_targets();
}

void FxRack::set_mod_type(int type) noexcept {
    const int clamped = std::clamp(type, 0, 2);
    if (clamped != mod_type_) {
        mod_type_ = clamped;
        phaser_update_counter_ = 0;
    }
}

void FxRack::set_mod_rate_hz(float rate_hz) noexcept {
    mod_rate_value_ = clampf(rate_hz, 0.05f, 10.0f);
    update_mod_targets();
}

void FxRack::set_mod_depth(float depth) noexcept {
    mod_depth_value_ = clampf(depth, 0.0f, 1.0f);
    update_mod_targets();
}

void FxRack::set_mod_mix(float mix) noexcept {
    mod_mix_value_ = clampf(mix, 0.0f, 1.0f);
    update_mod_targets();
}

void FxRack::set_delay_enabled(bool enabled) noexcept {
    delay_enabled_ = enabled;
    update_delay_targets();
}

void FxRack::set_delay_mix(float mix) noexcept {
    delay_mix_value_ = clampf(mix, 0.0f, 1.0f);
    update_delay_targets();
}

void FxRack::set_delay_time_ms(float time_ms) noexcept {
    delay_time_value_ = clampf(time_ms, 1.0f, max_delay_ms_);
    update_delay_targets();
}

void FxRack::set_delay_feedback(float feedback) noexcept {
    delay_feedback_value_ = clampf(feedback, 0.0f, kMaxFeedback);
    update_delay_targets();
}

void FxRack::set_reverb_enabled(bool enabled) noexcept {
    reverb_enabled_ = enabled;
    update_reverb_targets();
}

void FxRack::set_reverb_mix(float mix) noexcept {
    reverb_mix_value_ = clampf(mix, 0.0f, 1.0f);
    update_reverb_targets();
}

void FxRack::set_reverb_room_size(float room_size) noexcept {
    reverb_room_value_ = clampf(room_size, 0.0f, 1.0f);
    update_reverb_targets();
}

void FxRack::set_reverb_decay(float decay) noexcept {
    reverb_decay_value_ = clampf(decay, 0.0f, 1.0f);
    update_reverb_targets();
}

void FxRack::update_eq_targets() noexcept {
    const bool active = enabled_ && eq_enabled_;
    eq_low_gain_.set_target(active ? db_to_linear(eq_low_db_) : 1.0f);
    eq_mid_gain_.set_target(active ? db_to_linear(eq_mid_db_) : 1.0f);
    eq_high_gain_.set_target(active ? db_to_linear(eq_high_db_) : 1.0f);
}

void FxRack::update_drive_targets() noexcept {
    const bool active = enabled_ && drive_enabled_;
    drive_amount_.set_target(active ? drive_value_ : 0.0f);
    drive_mix_.set_target(active ? drive_mix_value_ : 0.0f);
}

void FxRack::update_mod_targets() noexcept {
    mod_rate_.set_target(mod_rate_value_);
    mod_depth_.set_target(mod_depth_value_);
    mod_mix_.set_target((enabled_ && mod_enabled_) ? mod_mix_value_ : 0.0f);
}

void FxRack::update_delay_targets() noexcept {
    delay_time_ms_.set_target(clampf(delay_time_value_, 1.0f, max_delay_ms_));
    delay_feedback_.set_target(clampf(delay_feedback_value_, 0.0f, kMaxFeedback));
    delay_mix_.set_target((enabled_ && delay_enabled_) ? delay_mix_value_ : 0.0f);
}

void FxRack::update_reverb_targets() noexcept {
    reverb_room_.set_target(reverb_room_value_);
    reverb_decay_.set_target(reverb_decay_value_);
    reverb_mix_.set_target((enabled_ && reverb_enabled_) ? reverb_mix_value_
                                                         : 0.0f);
}

// ---------------------------------------------------------------------------
// Stage activity / CPU bypass
// ---------------------------------------------------------------------------

bool FxRack::eq_active() const noexcept {
    return eq_low_gain_.is_smoothing() || eq_mid_gain_.is_smoothing() ||
           eq_high_gain_.is_smoothing() ||
           std::fabs(eq_low_gain_.current() - 1.0f) > kActiveEps ||
           std::fabs(eq_mid_gain_.current() - 1.0f) > kActiveEps ||
           std::fabs(eq_high_gain_.current() - 1.0f) > kActiveEps;
}

bool FxRack::drive_active() const noexcept {
    const bool drive_present =
        drive_amount_.is_smoothing() || drive_amount_.current() > kActiveEps;
    const bool mix_present =
        drive_mix_.is_smoothing() || drive_mix_.current() > kActiveEps;
    return drive_present && mix_present;
}

bool FxRack::mod_active() const noexcept {
    return mod_mix_.is_smoothing() || mod_mix_.current() > kActiveEps;
}

bool FxRack::delay_active() const noexcept {
    return delay_mix_.is_smoothing() || delay_mix_.current() > kActiveEps;
}

bool FxRack::reverb_active() const noexcept {
    return reverb_mix_.is_smoothing() || reverb_mix_.current() > kActiveEps;
}

// ---------------------------------------------------------------------------
// DSP stages
// ---------------------------------------------------------------------------

void FxRack::process_eq_sample(float& left, float& right) noexcept {
    const float gain_low = advance_smoother(eq_low_gain_);
    const float gain_mid = advance_smoother(eq_mid_gain_);
    const float gain_high = advance_smoother(eq_high_gain_);

    const auto process_channel = [&](float input, Biquad& low_filter,
                                     Biquad& mid_filter) noexcept -> float {
        const float low = low_filter.process(input);
        const float up_to_mid = mid_filter.process(input);
        const float mid = up_to_mid - low;
        const float high = input - up_to_mid;
        return low * gain_low + mid * gain_mid + high * gain_high;
    };

    left = process_channel(left, eq_low_l_, eq_mid_l_);
    right = process_channel(right, eq_low_r_, eq_mid_r_);
}

void FxRack::process_drive_sample(float& left, float& right) noexcept {
    const float drive = advance_smoother(drive_amount_);
    const float mix = advance_smoother(drive_mix_);
    const float pre_gain = 1.0f + drive * 16.0f;
    const float compensation = 1.0f / (1.0f + drive * 4.0f);

    const float wet_left = fast_tanh(left * pre_gain) * compensation;
    const float wet_right = fast_tanh(right * pre_gain) * compensation;
    left += mix * (wet_left - left);
    right += mix * (wet_right - right);
}

void FxRack::process_mod_sample(float& left, float& right) noexcept {
    const float rate = advance_smoother(mod_rate_);
    const float depth = advance_smoother(mod_depth_);
    const float mix = advance_smoother(mod_mix_);

    const float lfo_left = std::sin(kTwoPiF * mod_lfo_phase_);
    mod_lfo_phase_ += rate / static_cast<float>(sample_rate_);
    if (mod_lfo_phase_ >= 1.0f) {
        mod_lfo_phase_ -= std::floor(mod_lfo_phase_);
    }
    const float lfo_right =
        std::sin(kTwoPiF * (mod_lfo_phase_ + 0.25f));

    const float dry_left = left;
    const float dry_right = right;
    float wet_left = dry_left;
    float wet_right = dry_right;

    switch (mod_type_) {
    case 1: { // Tremolo
        const float lfo = 0.5f * (lfo_left + lfo_right);
        const float gain = 1.0f - depth * 0.5f * (1.0f - lfo);
        wet_left = dry_left * gain;
        wet_right = dry_right * gain;
        break;
    }
    case 2: { // Phaser
        const float sweep = clampf(depth * lfo_left, -1.0f, 1.0f);
        const float max_frequency =
            std::max(40.0f, static_cast<float>(sample_rate_ * 0.45));
        const float frequency = clampf(
            600.0f * std::exp2(2.0f * sweep), 40.0f, max_frequency);
        if (phaser_update_counter_ == 0) {
            const float tangent = std::tan(
                kPiF * frequency / static_cast<float>(sample_rate_));
            phaser_coeff_ = clampf((1.0f - tangent) / (1.0f + tangent),
                                   -0.999f, 0.999f);
        }
        ++phaser_update_counter_;
        if (phaser_update_counter_ >= 16) {
            phaser_update_counter_ = 0;
        }

        float state_left = dry_left;
        float state_right = dry_right;
        for (int stage = 0; stage < kPhaserStages; ++stage) {
            const auto index = static_cast<std::size_t>(stage);
            const float out_l =
                phaser_coeff_ * state_left + phaser_left_[index];
            phaser_left_[index] =
                flush_tiny(state_left - phaser_coeff_ * out_l);
            state_left = out_l;

            const float out_r =
                phaser_coeff_ * state_right + phaser_right_[index];
            phaser_right_[index] =
                flush_tiny(state_right - phaser_coeff_ * out_r);
            state_right = out_r;
        }
        wet_left = state_left;
        wet_right = state_right;
        break;
    }
    case 0:
    default: { // Chorus
        chorus_left_[chorus_index_] = flush_tiny(dry_left);
        chorus_right_[chorus_index_] = flush_tiny(dry_right);

        const float base_samples = kChorusBaseMs * samples_per_ms_;
        const float modulation =
            kChorusDepthMs * depth * samples_per_ms_;
        const float max_delay = static_cast<float>(chorus_size_ - 2);
        const float delay_left =
            clampf(base_samples + modulation * lfo_left, 1.0f, max_delay);
        const float delay_right =
            clampf(base_samples + modulation * lfo_right, 1.0f, max_delay);

        wet_left = read_fractional(chorus_left_, chorus_mask_, chorus_index_,
                                   delay_left);
        wet_right = read_fractional(chorus_right_, chorus_mask_, chorus_index_,
                                    delay_right);
        chorus_index_ = (chorus_index_ + 1) & chorus_mask_;
        break;
    }
    }

    left = dry_left + mix * (wet_left - dry_left);
    right = dry_right + mix * (wet_right - dry_right);
}

void FxRack::process_delay_sample(float& left, float& right) noexcept {
    const float mix = advance_smoother(delay_mix_);
    const float time_ms = advance_smoother(delay_time_ms_);
    const float feedback = advance_smoother(delay_feedback_);

    const float max_delay = static_cast<float>(delay_size_ - 2);
    const float delay_samples =
        clampf(time_ms * samples_per_ms_, 1.0f, max_delay);

    const float wet_left = read_fractional(delay_left_, delay_mask_,
                                           delay_index_, delay_samples);
    const float wet_right = read_fractional(delay_right_, delay_mask_,
                                            delay_index_, delay_samples);

    delay_left_[delay_index_] =
        flush_tiny(soft_limit(left + feedback * wet_left));
    delay_right_[delay_index_] =
        flush_tiny(soft_limit(right + feedback * wet_right));
    delay_index_ = (delay_index_ + 1) & delay_mask_;

    left += mix * (wet_left - left);
    right += mix * (wet_right - right);
}

void FxRack::process_reverb_sample(float& left, float& right) noexcept {
    const float mix = advance_smoother(reverb_mix_);
    const float room = advance_smoother(reverb_room_);
    const float decay = advance_smoother(reverb_decay_);

    const float feedback =
        clampf(0.65f + 0.30f * 0.5f * (room + decay), 0.55f, kMaxFeedback);

    const float input_left = (left * 0.7f + right * 0.3f) * kReverbInputGain;
    const float input_right = (right * 0.7f + left * 0.3f) * kReverbInputGain;

    float wet_left = 0.0f;
    float wet_right = 0.0f;
    for (int index = 0; index < kCombCount; ++index) {
        const auto slot = static_cast<std::size_t>(index);
        wet_left += reverb_comb_left_[slot].process(input_left, feedback,
                                                    kReverbDamping);
        wet_right += reverb_comb_right_[slot].process(input_right, feedback,
                                                      kReverbDamping);
    }
    const float comb_scale = 1.0f / static_cast<float>(kCombCount);
    wet_left *= comb_scale;
    wet_right *= comb_scale;

    for (int index = 0; index < kAllpassCount; ++index) {
        const auto slot = static_cast<std::size_t>(index);
        wet_left = reverb_allpass_left_[slot].process(wet_left, 0.5f);
        wet_right = reverb_allpass_right_[slot].process(wet_right, 0.5f);
    }

    left += mix * (wet_left - left);
    right += mix * (wet_right - right);
}

void FxRack::process_chunk(float* left, float* right,
                           uint32_t num_frames) noexcept {
    const bool eq_on = eq_active();
    const bool drive_on = drive_active();
    const bool mod_on = mod_active();
    const bool delay_on = delay_active();
    const bool reverb_on = reverb_active();

    if (!eq_on && eq_was_active_) {
        clear_eq_state();
    }
    if (!mod_on && mod_was_active_) {
        clear_mod_state();
    }
    if (!delay_on && delay_was_active_) {
        clear_delay_state();
    }
    if (!reverb_on && reverb_was_active_) {
        clear_reverb_state();
    }
    eq_was_active_ = eq_on;
    drive_was_active_ = drive_on;
    mod_was_active_ = mod_on;
    delay_was_active_ = delay_on;
    reverb_was_active_ = reverb_on;

    if (!eq_on && !drive_on && !mod_on && !delay_on && !reverb_on) {
        return;
    }

    for (uint32_t frame = 0; frame < num_frames; ++frame) {
        float l = left[frame];
        float r = right[frame];
        if (!std::isfinite(l)) {
            l = 0.0f;
        }
        if (!std::isfinite(r)) {
            r = 0.0f;
        }

        if (eq_on) {
            process_eq_sample(l, r);
        }
        if (drive_on) {
            process_drive_sample(l, r);
        }
        if (mod_on) {
            process_mod_sample(l, r);
        }
        if (delay_on) {
            process_delay_sample(l, r);
        }
        if (reverb_on) {
            process_reverb_sample(l, r);
        }

        if (!std::isfinite(l)) {
            l = 0.0f;
        }
        if (!std::isfinite(r)) {
            r = 0.0f;
        }
        left[frame] = flush_tiny(l);
        right[frame] = flush_tiny(r);
    }
}

void FxRack::process(float* left, float* right,
                     uint32_t num_frames) noexcept {
    if (left == nullptr || right == nullptr || num_frames == 0) {
        return;
    }

    uint32_t offset = 0;
    while (offset < num_frames) {
        const uint32_t chunk = std::min(num_frames - offset, max_block_size_);
        process_chunk(left + offset, right + offset, chunk);
        offset += chunk;
    }
}

} // namespace openstage
