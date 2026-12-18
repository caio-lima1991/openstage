// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "param_smoother.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace openstage {

/**
 * Lightweight, fixed-allocation stereo FX rack.
 *
 * The rack is a chain of independently bypassable stages:
 *   3-band EQ -> Drive/Amp -> Modulation -> Delay -> Reverb
 *
 * All delay lines, modulation buffers, reverb tanks and filter states are
 * allocated in the constructor (called from stage_create()).  process() is
 * allocation-free, lock-free and performs no I/O, so it is safe on the audio
 * thread.  Every continuous control is smoothed with ParamSmoother before it
 * reaches the DSP.
 */
class FxRack {
public:
    FxRack(double sample_rate, uint32_t max_block_size);
    ~FxRack() = default;

    FxRack(const FxRack&) = delete;
    FxRack& operator=(const FxRack&) = delete;

    /** Audio thread: clear all delay lines, filter and modulation state. */
    void reset() noexcept;

    /** Audio thread: process an in-place stereo block. */
    void process(float* left, float* right, uint32_t num_frames) noexcept;

    /** Alias matching the module naming used by the engine. */
    void process_block(float* left, float* right,
                       uint32_t num_frames) noexcept {
        process(left, right, num_frames);
    }

    uint32_t max_block_size() const noexcept { return max_block_size_; }

    void set_enabled(bool enabled) noexcept;

    void set_eq_enabled(bool enabled) noexcept;
    void set_eq_low_db(float db) noexcept;
    void set_eq_mid_db(float db) noexcept;
    void set_eq_high_db(float db) noexcept;

    void set_drive_enabled(bool enabled) noexcept;
    void set_drive(float drive) noexcept;
    void set_drive_mix(float mix) noexcept;

    void set_mod_enabled(bool enabled) noexcept;
    void set_mod_type(int type) noexcept;
    void set_mod_rate_hz(float rate_hz) noexcept;
    void set_mod_depth(float depth) noexcept;
    void set_mod_mix(float mix) noexcept;

    void set_delay_enabled(bool enabled) noexcept;
    void set_delay_mix(float mix) noexcept;
    void set_delay_time_ms(float time_ms) noexcept;
    void set_delay_feedback(float feedback) noexcept;

    void set_reverb_enabled(bool enabled) noexcept;
    void set_reverb_mix(float mix) noexcept;
    void set_reverb_room_size(float room_size) noexcept;
    void set_reverb_decay(float decay) noexcept;

private:
    struct Biquad {
        float b0{1.0f};
        float b1{0.0f};
        float b2{0.0f};
        float a1{0.0f};
        float a2{0.0f};
        float z1{0.0f};
        float z2{0.0f};

        void set_lowpass(double sample_rate, double cutoff_hz,
                         double q) noexcept;
        float process(float x) noexcept;
        void reset() noexcept {
            z1 = 0.0f;
            z2 = 0.0f;
        }
    };

    struct CombFilter {
        std::vector<float> buffer{};
        uint32_t index{0};
        float filter_store{0.0f};

        void allocate(std::size_t length);
        void reset() noexcept;
        float process(float input, float feedback, float damping) noexcept;
    };

    struct AllpassFilter {
        std::vector<float> buffer{};
        uint32_t index{0};

        void allocate(std::size_t length);
        void reset() noexcept;
        float process(float input, float feedback) noexcept;
    };

    static constexpr int kCombCount = 6;
    static constexpr int kAllpassCount = 2;
    static constexpr int kPhaserStages = 4;

    void update_eq_targets() noexcept;
    void update_drive_targets() noexcept;
    void update_mod_targets() noexcept;
    void update_delay_targets() noexcept;
    void update_reverb_targets() noexcept;

    bool eq_active() const noexcept;
    bool drive_active() const noexcept;
    bool mod_active() const noexcept;
    bool delay_active() const noexcept;
    bool reverb_active() const noexcept;

    void clear_eq_state() noexcept;
    void clear_mod_state() noexcept;
    void clear_delay_state() noexcept;
    void clear_reverb_state() noexcept;

    void process_chunk(float* left, float* right,
                       uint32_t num_frames) noexcept;
    void process_eq_sample(float& left, float& right) noexcept;
    void process_drive_sample(float& left, float& right) noexcept;
    void process_mod_sample(float& left, float& right) noexcept;
    void process_delay_sample(float& left, float& right) noexcept;
    void process_reverb_sample(float& left, float& right) noexcept;

    static float advance_smoother(ParamSmoother& smoother) noexcept;
    static float soft_limit(float x) noexcept;
    static float fast_tanh(float x) noexcept;
    static float db_to_linear(float db) noexcept;
    static float flush_tiny(float x) noexcept;
    static float read_fractional(const std::vector<float>& buffer,
                                 std::size_t mask, std::size_t write_index,
                                 float delay_samples) noexcept;

    double sample_rate_;
    uint32_t max_block_size_;
    float samples_per_ms_{48.0f};
    float max_delay_ms_{2000.0f};

    // Delay stage (power-of-two circular buffers).
    std::vector<float> delay_left_{};
    std::vector<float> delay_right_{};
    std::size_t delay_size_{0};
    std::size_t delay_mask_{0};
    std::size_t delay_index_{0};

    // Chorus modulation delay line.
    std::vector<float> chorus_left_{};
    std::vector<float> chorus_right_{};
    std::size_t chorus_size_{0};
    std::size_t chorus_mask_{0};
    std::size_t chorus_index_{0};

    // Fixed-crossover 3-band EQ.
    Biquad eq_low_l_{};
    Biquad eq_low_r_{};
    Biquad eq_mid_l_{};
    Biquad eq_mid_r_{};

    // Phaser all-pass states and LFO.
    std::array<float, kPhaserStages> phaser_left_{};
    std::array<float, kPhaserStages> phaser_right_{};
    float phaser_coeff_{0.0f};
    uint32_t phaser_update_counter_{0};
    float mod_lfo_phase_{0.0f};

    // Compact stereo reverb tank (Freeverb-inspired).
    std::array<CombFilter, kCombCount> reverb_comb_left_{};
    std::array<CombFilter, kCombCount> reverb_comb_right_{};
    std::array<AllpassFilter, kAllpassCount> reverb_allpass_left_{};
    std::array<AllpassFilter, kAllpassCount> reverb_allpass_right_{};

    // Smoothed parameters.
    ParamSmoother eq_low_gain_{1.0f, 1.0, 5.0};
    ParamSmoother eq_mid_gain_{1.0f, 1.0, 5.0};
    ParamSmoother eq_high_gain_{1.0f, 1.0, 5.0};
    ParamSmoother drive_amount_{0.0f, 1.0, 5.0};
    ParamSmoother drive_mix_{1.0f, 1.0, 5.0};
    ParamSmoother mod_rate_{0.6f, 1.0, 5.0};
    ParamSmoother mod_depth_{0.5f, 1.0, 5.0};
    ParamSmoother mod_mix_{0.0f, 1.0, 5.0};
    ParamSmoother delay_time_ms_{350.0f, 1.0, 20.0};
    ParamSmoother delay_feedback_{0.35f, 1.0, 5.0};
    ParamSmoother delay_mix_{0.0f, 1.0, 5.0};
    ParamSmoother reverb_room_{0.5f, 1.0, 5.0};
    ParamSmoother reverb_decay_{0.5f, 1.0, 5.0};
    ParamSmoother reverb_mix_{0.0f, 1.0, 5.0};

    // Raw control values.
    bool enabled_{true};
    bool eq_enabled_{true};
    bool drive_enabled_{true};
    bool mod_enabled_{true};
    bool delay_enabled_{true};
    bool reverb_enabled_{true};

    float eq_low_db_{0.0f};
    float eq_mid_db_{0.0f};
    float eq_high_db_{0.0f};
    float drive_value_{0.0f};
    float drive_mix_value_{1.0f};
    int mod_type_{0};
    float mod_rate_value_{0.6f};
    float mod_depth_value_{0.5f};
    float mod_mix_value_{0.0f};
    float delay_time_value_{350.0f};
    float delay_feedback_value_{0.35f};
    float delay_mix_value_{0.0f};
    float reverb_room_value_{0.5f};
    float reverb_decay_value_{0.5f};
    float reverb_mix_value_{0.0f};

    bool eq_was_active_{false};
    bool drive_was_active_{false};
    bool mod_was_active_{false};
    bool delay_was_active_{false};
    bool reverb_was_active_{false};
};

} // namespace openstage
