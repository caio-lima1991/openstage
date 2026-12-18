// SPDX-License-Identifier: GPL-3.0-or-later

#include "openstage/stage_dsp.h"

#include "fx_rack.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

namespace {

void check_impl(bool condition, const char* expression, const char* file,
                int line) {
    if (!condition) {
        std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", file, line,
                     expression);
        std::exit(EXIT_FAILURE);
    }
}

#define CHECK(condition) check_impl((condition), #condition, __FILE__, __LINE__)

constexpr double kSampleRate = 48000.0;
constexpr uint32_t kBlockSize = 256;

struct Render {
    std::vector<float> left;
    std::vector<float> right;
    bool finite{true};
    float peak{0.0f};
    float max_jump{0.0f};
};

void set_param(StageEngine* engine, StageParamId id, float value) {
    CHECK(stage_set_param(engine, static_cast<uint32_t>(id), value));
}

void push_note_on(StageEngine* engine, uint8_t note, uint8_t velocity) {
    const uint8_t message[3] = {0x90u, note, velocity};
    CHECK(stage_push_midi(engine, 0, message, 3));
}

void push_note_off(StageEngine* engine, uint8_t note) {
    const uint8_t message[3] = {0x80u, note, 0};
    CHECK(stage_push_midi(engine, 0, message, 3));
}

void configure_synth_only(StageEngine* engine) {
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_PIANO, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_PIANO, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_ORGAN, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_ORGAN, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_VOLUME_DB, -120.0f);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_SYNTH, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_VOLUME_DB, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SINE));
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 20000.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 0.0f);
}

StageEngine* create_synth_engine() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    configure_synth_only(engine);
    // Commit queued parameters and let slot gains settle while silent.
    std::array<float, kBlockSize> left{};
    std::array<float, kBlockSize> right{};
    for (int block = 0; block < 4; ++block) {
        stage_process(engine, left.data(), right.data(), kBlockSize);
    }
    return engine;
}

Render render_blocks(StageEngine* engine, int blocks) {
    Render result;
    result.left.reserve(static_cast<std::size_t>(blocks) * kBlockSize);
    result.right.reserve(static_cast<std::size_t>(blocks) * kBlockSize);
    std::array<float, kBlockSize> left{};
    std::array<float, kBlockSize> right{};

    float previous_left = 0.0f;
    float previous_right = 0.0f;
    bool have_previous = false;
    for (int block = 0; block < blocks; ++block) {
        stage_process(engine, left.data(), right.data(), kBlockSize);
        for (uint32_t frame = 0; frame < kBlockSize; ++frame) {
            const float l = left[frame];
            const float r = right[frame];
            if (!std::isfinite(l) || !std::isfinite(r)) {
                result.finite = false;
            }
            result.peak = std::max(result.peak, std::fabs(l));
            result.peak = std::max(result.peak, std::fabs(r));
            if (have_previous) {
                result.max_jump =
                    std::max(result.max_jump, std::fabs(l - previous_left));
                result.max_jump =
                    std::max(result.max_jump, std::fabs(r - previous_right));
            }
            previous_left = l;
            previous_right = r;
            have_previous = true;
            result.left.push_back(l);
            result.right.push_back(r);
        }
    }
    return result;
}

float rms_difference(const std::vector<float>& a,
                     const std::vector<float>& b) {
    CHECK(a.size() == b.size());
    if (a.empty()) {
        return 0.0f;
    }
    double sum = 0.0;
    for (std::size_t index = 0; index < a.size(); ++index) {
        const double diff = static_cast<double>(a[index]) - b[index];
        sum += diff * diff;
    }
    return static_cast<float>(std::sqrt(sum / static_cast<double>(a.size())));
}

Render render_note(const std::vector<std::pair<StageParamId, float>>& params,
                   int blocks, bool enabled = true) {
    StageEngine* engine = create_synth_engine();
    for (const auto& [id, value] : params) {
        set_param(engine, id, value);
    }
    if (!enabled) {
        // Disable every stage explicitly; parameters must not leak through.
        set_param(engine, STAGE_PARAM_FX_EQ_ENABLE, 0.0f);
        set_param(engine, STAGE_PARAM_FX_DRIVE_ENABLE, 0.0f);
        set_param(engine, STAGE_PARAM_FX_MOD_ENABLE, 0.0f);
        set_param(engine, STAGE_PARAM_FX_DELAY_ENABLE, 0.0f);
        set_param(engine, STAGE_PARAM_FX_REVERB_ENABLE, 0.0f);
    }
    push_note_on(engine, 69, 110);
    Render result = render_blocks(engine, blocks);
    push_note_off(engine, 69);
    stage_destroy(engine);
    return result;
}

Render render_reference(int blocks) {
    return render_note({}, blocks, false);
}

void check_effect(const char* name,
                  const std::vector<std::pair<StageParamId, float>>& params,
                  const Render& reference, float min_difference) {
    const Render active = render_note(params, 24);
    CHECK(active.finite);
    const float difference =
        rms_difference(active.left, reference.left);
    if (!(difference > min_difference)) {
        std::fprintf(stderr, "%s: active diff %g <= %g\n", name, difference,
                     min_difference);
    }
    CHECK(difference > min_difference);

    const Render bypassed = render_note(params, 24, false);
    CHECK(bypassed.finite);
    const float bypass_difference =
        rms_difference(bypassed.left, reference.left);
    if (!(bypass_difference < 1.0e-6f)) {
        std::fprintf(stderr, "%s: bypass diff %g\n", name,
                     bypass_difference);
    }
    CHECK(bypass_difference < 1.0e-6f);
}

// ---------------------------------------------------------------------------
// Bypass vs activation for every stage
// ---------------------------------------------------------------------------

void test_bypass_vs_active() {
    const Render reference = render_reference(24);
    CHECK(reference.finite);
    CHECK(reference.peak > 1.0e-2f);

    check_effect("eq",
                 {{STAGE_PARAM_FX_EQ_ENABLE, 1.0f},
                  {STAGE_PARAM_FX_EQ_LOW_DB, 12.0f},
                  {STAGE_PARAM_FX_EQ_MID_DB, -9.0f},
                  {STAGE_PARAM_FX_EQ_HIGH_DB, 10.0f}},
                 reference, 1.0e-3f);

    check_effect("drive",
                 {{STAGE_PARAM_FX_DRIVE_ENABLE, 1.0f},
                  {STAGE_PARAM_FX_DRIVE, 0.8f},
                  {STAGE_PARAM_FX_DRIVE_MIX, 1.0f}},
                 reference, 1.0e-3f);

    check_effect("mod_chorus",
                 {{STAGE_PARAM_FX_MOD_ENABLE, 1.0f},
                  {STAGE_PARAM_FX_MOD_TYPE,
                   static_cast<float>(STAGE_FX_MOD_CHORUS)},
                  {STAGE_PARAM_FX_MOD_RATE_HZ, 2.0f},
                  {STAGE_PARAM_FX_MOD_DEPTH, 0.8f},
                  {STAGE_PARAM_FX_CHORUS_MIX, 0.7f}},
                 reference, 1.0e-3f);

    check_effect("mod_tremolo",
                 {{STAGE_PARAM_FX_MOD_ENABLE, 1.0f},
                  {STAGE_PARAM_FX_MOD_TYPE,
                   static_cast<float>(STAGE_FX_MOD_TREMOLO)},
                  {STAGE_PARAM_FX_MOD_RATE_HZ, 4.0f},
                  {STAGE_PARAM_FX_MOD_DEPTH, 0.8f},
                  {STAGE_PARAM_FX_MOD_MIX, 0.7f}},
                 reference, 1.0e-3f);

    check_effect("mod_phaser",
                 {{STAGE_PARAM_FX_MOD_ENABLE, 1.0f},
                  {STAGE_PARAM_FX_MOD_TYPE,
                   static_cast<float>(STAGE_FX_MOD_PHASER)},
                  {STAGE_PARAM_FX_MOD_RATE_HZ, 1.5f},
                  {STAGE_PARAM_FX_MOD_DEPTH, 0.8f},
                  {STAGE_PARAM_FX_MOD_MIX, 0.7f}},
                 reference, 1.0e-3f);

    check_effect("delay",
                 {{STAGE_PARAM_FX_DELAY_ENABLE, 1.0f},
                  {STAGE_PARAM_FX_DELAY_MIX, 0.6f},
                  {STAGE_PARAM_FX_DELAY_TIME_MS, 25.0f},
                  {STAGE_PARAM_FX_DELAY_FEEDBACK, 0.5f}},
                 reference, 1.0e-3f);

    check_effect("reverb",
                 {{STAGE_PARAM_FX_REVERB_ENABLE, 1.0f},
                  {STAGE_PARAM_FX_REVERB_MIX, 0.7f},
                  {STAGE_PARAM_FX_REVERB_ROOM_SIZE, 0.9f},
                  {STAGE_PARAM_FX_REVERB_DECAY, 0.9f}},
                 reference, 1.0e-3f);

    // Global bypass disables every stage at once.
    const Render global_bypass = render_note(
        {{STAGE_PARAM_FX_ENABLE, 0.0f},
         {STAGE_PARAM_FX_EQ_LOW_DB, 15.0f},
         {STAGE_PARAM_FX_DRIVE, 0.9f},
         {STAGE_PARAM_FX_CHORUS_MIX, 0.8f},
         {STAGE_PARAM_FX_DELAY_MIX, 0.8f},
         {STAGE_PARAM_FX_REVERB_MIX, 0.8f}},
        24);
    CHECK(global_bypass.finite);
    CHECK(rms_difference(global_bypass.left, reference.left) < 1.0e-6f);
}

// ---------------------------------------------------------------------------
// Continuous parameter modulation during stage_process()
// ---------------------------------------------------------------------------

void test_continuous_parameter_changes() {
    StageEngine* engine = create_synth_engine();
    set_param(engine, STAGE_PARAM_FX_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_FX_EQ_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_FX_DRIVE_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_FX_MOD_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_FX_DELAY_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_FX_REVERB_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_FX_MOD_MIX, 0.5f);
    set_param(engine, STAGE_PARAM_FX_DELAY_MIX, 0.4f);
    set_param(engine, STAGE_PARAM_FX_REVERB_MIX, 0.4f);
    push_note_on(engine, 60, 110);

    std::array<float, kBlockSize> left{};
    std::array<float, kBlockSize> right{};
    bool finite = true;
    float peak = 0.0f;
    float max_jump = 0.0f;
    float previous_left = 0.0f;
    float previous_right = 0.0f;
    bool have_previous = false;

    constexpr int kBlocks = 240;
    for (int block = 0; block < kBlocks; ++block) {
        const float phase = static_cast<float>(block) /
                            static_cast<float>(kBlocks);
        const float sweep = std::sin(phase * 6.2831853f * 2.0f);

        set_param(engine, STAGE_PARAM_FX_EQ_LOW_DB, 18.0f * sweep);
        set_param(engine, STAGE_PARAM_FX_EQ_MID_DB, -18.0f * sweep);
        set_param(engine, STAGE_PARAM_FX_EQ_HIGH_DB,
                  18.0f * std::sin(phase * 6.2831853f * 3.0f));
        set_param(engine, STAGE_PARAM_FX_DRIVE,
                  0.5f + 0.5f * std::sin(phase * 6.2831853f * 5.0f));
        set_param(engine, STAGE_PARAM_FX_DRIVE_MIX,
                  0.5f + 0.5f * sweep);
        set_param(engine, STAGE_PARAM_FX_MOD_TYPE,
                  static_cast<float>(block / 40 % 3));
        set_param(engine, STAGE_PARAM_FX_MOD_RATE_HZ,
                  0.05f + 9.95f * (0.5f + 0.5f * sweep));
        set_param(engine, STAGE_PARAM_FX_MOD_DEPTH, 0.5f + 0.5f * sweep);
        set_param(engine, STAGE_PARAM_FX_MOD_MIX, 0.5f + 0.5f * sweep);
        // Keep delay time changes musically continuous to avoid extreme
        // pitch-shift sweeps while still covering a wide range.
        set_param(engine, STAGE_PARAM_FX_DELAY_TIME_MS,
                  20.0f + 280.0f * (0.5f + 0.5f * sweep));
        set_param(engine, STAGE_PARAM_FX_DELAY_MIX,
                  0.5f + 0.5f * sweep);
        set_param(engine, STAGE_PARAM_FX_DELAY_FEEDBACK,
                  sweep > 0.0f ? 0.95f : 0.0f);
        set_param(engine, STAGE_PARAM_FX_REVERB_ROOM_SIZE,
                  0.5f + 0.5f * sweep);
        set_param(engine, STAGE_PARAM_FX_REVERB_DECAY,
                  0.5f - 0.5f * sweep);
        set_param(engine, STAGE_PARAM_FX_REVERB_MIX, 0.5f + 0.5f * sweep);

        // Exercise click-free live bypass transitions as well.
        if (block == 120 || block == 180) {
            set_param(engine, STAGE_PARAM_FX_DRIVE_ENABLE, 0.0f);
            set_param(engine, STAGE_PARAM_FX_DELAY_ENABLE, 0.0f);
        }
        if (block == 150) {
            set_param(engine, STAGE_PARAM_FX_DRIVE_ENABLE, 1.0f);
            set_param(engine, STAGE_PARAM_FX_DELAY_ENABLE, 1.0f);
        }

        stage_process(engine, left.data(), right.data(), kBlockSize);
        for (uint32_t frame = 0; frame < kBlockSize; ++frame) {
            const float l = left[frame];
            const float r = right[frame];
            if (!std::isfinite(l) || !std::isfinite(r)) {
                finite = false;
            }
            if (std::fpclassify(l) == FP_SUBNORMAL ||
                std::fpclassify(r) == FP_SUBNORMAL) {
                finite = false;
            }
            peak = std::max(peak, std::fabs(l));
            peak = std::max(peak, std::fabs(r));
            if (have_previous) {
                max_jump = std::max(max_jump, std::fabs(l - previous_left));
                max_jump = std::max(max_jump, std::fabs(r - previous_right));
            }
            previous_left = l;
            previous_right = r;
            have_previous = true;
        }
    }

    CHECK(finite);
    CHECK(peak > 1.0e-2f);
    CHECK(peak <= 1.0f + 1.0e-4f);
    CHECK(max_jump < 0.35f);

    // Extreme but finite parameter values must be clamped safely.
    set_param(engine, STAGE_PARAM_FX_EQ_LOW_DB, 1000.0f);
    set_param(engine, STAGE_PARAM_FX_EQ_MID_DB, -1000.0f);
    set_param(engine, STAGE_PARAM_FX_EQ_HIGH_DB, 1000.0f);
    set_param(engine, STAGE_PARAM_FX_DRIVE, 1000.0f);
    set_param(engine, STAGE_PARAM_FX_MOD_RATE_HZ, -50.0f);
    set_param(engine, STAGE_PARAM_FX_MOD_DEPTH, 1000.0f);
    set_param(engine, STAGE_PARAM_FX_DELAY_MIX, 1000.0f);
    set_param(engine, STAGE_PARAM_FX_DELAY_TIME_MS, 100000.0f);
    set_param(engine, STAGE_PARAM_FX_DELAY_FEEDBACK, 1000.0f);
    set_param(engine, STAGE_PARAM_FX_REVERB_MIX, 1000.0f);
    set_param(engine, STAGE_PARAM_FX_REVERB_ROOM_SIZE, 1000.0f);
    set_param(engine, STAGE_PARAM_FX_REVERB_DECAY, 1000.0f);
    const Render extreme = render_blocks(engine, 64);
    CHECK(extreme.finite);
    CHECK(extreme.peak <= 1.0f + 1.0e-4f);

    push_note_off(engine, 60);
    (void)render_blocks(engine, 16);
    stage_destroy(engine);
}

// ---------------------------------------------------------------------------
// Direct FxRack safety: subnormals and silence flush
// ---------------------------------------------------------------------------

void test_fx_rack_denormals_and_preallocation() {
    openstage::FxRack rack(kSampleRate, kBlockSize);
    CHECK(rack.max_block_size() == kBlockSize);
    rack.set_eq_enabled(true);
    rack.set_eq_low_db(6.0f);
    rack.set_drive_enabled(true);
    rack.set_drive(0.5f);
    rack.set_drive_mix(1.0f);
    rack.set_mod_enabled(true);
    rack.set_mod_type(0);
    rack.set_mod_mix(0.5f);
    rack.set_delay_enabled(true);
    rack.set_delay_mix(0.5f);
    rack.set_delay_time_ms(10.0f);
    rack.set_delay_feedback(0.9f);
    rack.set_reverb_enabled(true);
    rack.set_reverb_mix(0.5f);
    rack.set_reverb_room_size(0.9f);
    rack.set_reverb_decay(0.9f);
    // Flush smoothers to their targets.
    std::vector<float> silence_left(kBlockSize, 0.0f);
    std::vector<float> silence_right(kBlockSize, 0.0f);
    for (int block = 0; block < 8; ++block) {
        rack.process(silence_left.data(), silence_right.data(), kBlockSize);
    }

    std::vector<float> tiny_left(kBlockSize, 1.0e-40f);
    std::vector<float> tiny_right(kBlockSize, 1.0e-40f);
    rack.process(tiny_left.data(), tiny_right.data(), kBlockSize);
    for (uint32_t frame = 0; frame < kBlockSize; ++frame) {
        CHECK(std::isfinite(tiny_left[frame]));
        CHECK(std::isfinite(tiny_right[frame]));
        CHECK(std::fpclassify(tiny_left[frame]) != FP_SUBNORMAL);
        CHECK(std::fpclassify(tiny_right[frame]) != FP_SUBNORMAL);
    }

    // A normal signal followed by silence must decay without subnormals or
    // runaway growth.
    std::vector<float> left(kBlockSize);
    std::vector<float> right(kBlockSize);
    for (uint32_t frame = 0; frame < kBlockSize; ++frame) {
        const float sample = 0.25f * std::sin(
            6.2831853f * 440.0f * static_cast<float>(frame) / 48000.0f);
        left[frame] = sample;
        right[frame] = sample;
    }
    for (int block = 0; block < 8; ++block) {
        rack.process(left.data(), right.data(), kBlockSize);
    }
    for (int block = 0; block < 1200; ++block) {
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        rack.process(left.data(), right.data(), kBlockSize);
    }
    float tail_peak = 0.0f;
    for (uint32_t frame = 0; frame < kBlockSize; ++frame) {
        CHECK(std::isfinite(left[frame]));
        CHECK(std::isfinite(right[frame]));
        CHECK(std::fpclassify(left[frame]) != FP_SUBNORMAL);
        CHECK(std::fpclassify(right[frame]) != FP_SUBNORMAL);
        tail_peak = std::max(tail_peak, std::fabs(left[frame]));
        tail_peak = std::max(tail_peak, std::fabs(right[frame]));
    }
    CHECK(tail_peak < 1.0e-3f);

    rack.reset();
    const std::vector<float> reset_silence = [&] {
        std::vector<float> zeros_left(kBlockSize, 0.0f);
        std::vector<float> zeros_right(kBlockSize, 0.0f);
        rack.process(zeros_left.data(), zeros_right.data(), kBlockSize);
        return zeros_left;
    }();
    for (float value : reset_silence) {
        CHECK(value == 0.0f);
    }
}

void test_parameter_validation() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    const std::array<uint32_t, 21> ids = {
        STAGE_PARAM_FX_DRIVE,
        STAGE_PARAM_FX_DELAY_MIX,
        STAGE_PARAM_FX_REVERB_MIX,
        STAGE_PARAM_FX_CHORUS_MIX,
        STAGE_PARAM_FX_EQ_ENABLE,
        STAGE_PARAM_FX_EQ_LOW_DB,
        STAGE_PARAM_FX_EQ_MID_DB,
        STAGE_PARAM_FX_EQ_HIGH_DB,
        STAGE_PARAM_FX_DRIVE_ENABLE,
        STAGE_PARAM_FX_DRIVE_MIX,
        STAGE_PARAM_FX_MOD_ENABLE,
        STAGE_PARAM_FX_MOD_TYPE,
        STAGE_PARAM_FX_MOD_RATE_HZ,
        STAGE_PARAM_FX_MOD_DEPTH,
        STAGE_PARAM_FX_DELAY_ENABLE,
        STAGE_PARAM_FX_DELAY_TIME_MS,
        STAGE_PARAM_FX_DELAY_FEEDBACK,
        STAGE_PARAM_FX_REVERB_ENABLE,
        STAGE_PARAM_FX_REVERB_ROOM_SIZE,
        STAGE_PARAM_FX_REVERB_DECAY,
        STAGE_PARAM_FX_ENABLE,
    };
    for (uint32_t id : ids) {
        CHECK(stage_set_param(engine, id, 0.5f));
    }
    CHECK(stage_set_param(engine, STAGE_PARAM_FX_ENABLE, 0.0f));
    CHECK(!stage_set_param(
        engine, STAGE_PARAM_FX_ENABLE,
        std::numeric_limits<float>::quiet_NaN()));
    CHECK(!stage_set_param(
        engine, STAGE_PARAM_FX_DELAY_TIME_MS,
        std::numeric_limits<float>::infinity()));
    stage_destroy(engine);
}

} // namespace

int main() {
    test_bypass_vs_active();
    test_continuous_parameter_changes();
    test_fx_rack_denormals_and_preallocation();
    test_parameter_validation();

    std::puts("all openstage FX rack tests passed");
    return EXIT_SUCCESS;
}
