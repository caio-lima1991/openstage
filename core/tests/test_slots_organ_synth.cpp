// SPDX-License-Identifier: GPL-3.0-or-later

#include "openstage/stage_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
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

struct AudioStats {
    float peak_left{0.0f};
    float peak_right{0.0f};
    float peak{0.0f};
    float rms{0.0f};
    bool finite{true};
};

void set_param(StageEngine* engine, StageParamId id, float value) {
    CHECK(stage_set_param(engine, static_cast<uint32_t>(id), value));
}

void push_midi(StageEngine* engine, uint32_t offset, uint8_t status,
               uint8_t data1, uint8_t data2) {
    const uint8_t message[3] = {status, data1, data2};
    CHECK(stage_push_midi(engine, offset, message, 3));
}

AudioStats render_blocks(StageEngine* engine, int blocks,
                         std::vector<float>* capture_left = nullptr,
                         std::vector<float>* capture_right = nullptr) {
    std::array<float, kBlockSize> left{};
    std::array<float, kBlockSize> right{};
    AudioStats stats;
    double sum_squares = 0.0;
    std::size_t sample_count = 0;

    if (capture_left != nullptr) {
        capture_left->clear();
        capture_left->reserve(static_cast<std::size_t>(blocks) * kBlockSize);
    }
    if (capture_right != nullptr) {
        capture_right->clear();
        capture_right->reserve(static_cast<std::size_t>(blocks) * kBlockSize);
    }

    for (int block = 0; block < blocks; ++block) {
        stage_process(engine, left.data(), right.data(), kBlockSize);
        for (uint32_t frame = 0; frame < kBlockSize; ++frame) {
            const float l = left[frame];
            const float r = right[frame];
            if (!std::isfinite(l) || !std::isfinite(r)) {
                stats.finite = false;
            }
            stats.peak_left = std::max(stats.peak_left, std::fabs(l));
            stats.peak_right = std::max(stats.peak_right, std::fabs(r));
            stats.peak = std::max(stats.peak, std::fabs(l));
            stats.peak = std::max(stats.peak, std::fabs(r));
            sum_squares += static_cast<double>(l) * l +
                           static_cast<double>(r) * r;
            sample_count += 2;
            if (capture_left != nullptr) capture_left->push_back(l);
            if (capture_right != nullptr) capture_right->push_back(r);
        }
    }
    if (sample_count > 0) {
        stats.rms = static_cast<float>(
            std::sqrt(sum_squares / static_cast<double>(sample_count)));
    }
    return stats;
}

AudioStats render_block(StageEngine* engine,
                        std::vector<float>* capture_left = nullptr,
                        std::vector<float>* capture_right = nullptr) {
    return render_blocks(engine, 1, capture_left, capture_right);
}

float rms_difference(const std::vector<float>& a, const std::vector<float>& b) {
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

void disable_piano(StageEngine* engine) {
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_PIANO, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_PIANO, 0.0f);
}

void configure_synth_only(StageEngine* engine) {
    disable_piano(engine);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_ORGAN, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_ORGAN, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_VOLUME_DB, -120.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_VOLUME_DB, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SAW));
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 12000.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.1f);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 10.0f);
}

// ---------------------------------------------------------------------------
// Organ slot
// ---------------------------------------------------------------------------

void test_organ_renders_and_controls() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    disable_piano(engine);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_SYNTH, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_SYNTH, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_ORGAN_VOLUME_DB, 0.0f);

    // Let disabled slots fade out completely.
    (void)render_blocks(engine, 24);

    // Default drawbars must produce an audible organ signal.
    push_midi(engine, 0, 0x90u, 60, 100);
    const AudioStats playing = render_blocks(engine, 8);
    CHECK(playing.finite);
    CHECK(playing.peak > 1.0e-2f);
    CHECK(playing.rms > 1.0e-3f);

    // Drawbars, percussion and Leslie speed are live controls.
    for (int drawbar = 0; drawbar < 9; ++drawbar) {
        const auto id = static_cast<StageParamId>(
            static_cast<uint32_t>(STAGE_PARAM_ORGAN_DRAWBAR_0) +
            static_cast<uint32_t>(drawbar));
        set_param(engine, id, static_cast<float>((drawbar + 3) % 9));
    }
    set_param(engine, STAGE_PARAM_ORGAN_PERCUSSION, 1.0f);
    const AudioStats changed = render_blocks(engine, 4);
    CHECK(changed.finite);
    CHECK(changed.rms > 1.0e-4f);

    set_param(engine, STAGE_PARAM_ORGAN_LESLIE_SPEED,
              static_cast<float>(STAGE_LESLIE_SPEED_FAST));
    CHECK(render_blocks(engine, 4).finite);
    set_param(engine, STAGE_PARAM_ORGAN_LESLIE_SPEED,
              static_cast<float>(STAGE_LESLIE_SPEED_STOP));
    CHECK(render_blocks(engine, 4).finite);
    set_param(engine, STAGE_PARAM_ORGAN_LESLIE_SPEED,
              static_cast<float>(STAGE_LESLIE_SPEED_SLOW));
    CHECK(render_blocks(engine, 4).finite);
    set_param(engine, STAGE_PARAM_ORGAN_PERCUSSION, 0.0f);

    // Restore default drawbars and release the note.
    const float defaults[9] = {8.0f, 8.0f, 6.0f, 0.0f, 0.0f,
                               0.0f, 0.0f, 0.0f, 0.0f};
    for (int drawbar = 0; drawbar < 9; ++drawbar) {
        const auto id = static_cast<StageParamId>(
            static_cast<uint32_t>(STAGE_PARAM_ORGAN_DRAWBAR_0) +
            static_cast<uint32_t>(drawbar));
        set_param(engine, id, defaults[drawbar]);
    }
    push_midi(engine, 0, 0x80u, 60, 0);

    // The organ release/reverb/rotary tail is bounded and then silent.
    (void)render_blocks(engine, 512);
    const AudioStats tail = render_block(engine);
    CHECK(tail.finite);
    CHECK(tail.peak < 1.0e-5f);

    stage_destroy(engine);
}

void test_organ_transpose_range_enable_and_offsets() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    disable_piano(engine);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_SYNTH, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_SYNTH, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_ORGAN_VOLUME_DB, 0.0f);
    (void)render_blocks(engine, 24);

    // Key range split: notes below key_low are ignored.
    set_param(engine, STAGE_PARAM_ORGAN_KEY_LOW, 60.0f);
    set_param(engine, STAGE_PARAM_ORGAN_KEY_HIGH, 84.0f);
    (void)render_blocks(engine, 2);
    push_midi(engine, 0, 0x90u, 48, 100);
    const AudioStats filtered = render_blocks(engine, 8);
    CHECK(filtered.peak < 1.0e-6f);
    push_midi(engine, 0, 0x80u, 48, 0);

    // In-range note with transpose; change transpose before note-off so the
    // engine must release the key that was actually started.
    set_param(engine, STAGE_PARAM_ORGAN_TRANSPOSE, 12.0f);
    (void)render_blocks(engine, 2);
    push_midi(engine, 0, 0x90u, 60, 100);
    const AudioStats transposed = render_blocks(engine, 8);
    CHECK(transposed.finite);
    CHECK(transposed.peak > 1.0e-2f);
    set_param(engine, STAGE_PARAM_ORGAN_TRANSPOSE, -7.0f);
    (void)render_blocks(engine, 2);
    push_midi(engine, 0, 0x80u, 60, 0);
    (void)render_blocks(engine, 512);
    const AudioStats released = render_block(engine);
    CHECK(released.peak < 1.0e-5f);

    // Disabling while a note is held must fade out, stop CPU work, and not
    // resurrect the note when the slot is enabled again.
    set_param(engine, STAGE_PARAM_ORGAN_TRANSPOSE, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_KEY_LOW, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_KEY_HIGH, 127.0f);
    (void)render_blocks(engine, 2);
    push_midi(engine, 0, 0x90u, 60, 100);
    CHECK(render_blocks(engine, 8).peak > 1.0e-2f);

    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 0.0f);
    (void)render_blocks(engine, 64);
    const AudioStats disabled = render_blocks(engine, 4);
    CHECK(disabled.peak < 1.0e-6f);

    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 1.0f);
    (void)render_blocks(engine, 32);
    const AudioStats reenabled_silent = render_blocks(engine, 4);
    CHECK(reenabled_silent.peak < 1.0e-6f);
    push_midi(engine, 0, 0x80u, 60, 0);

    // A new note after re-enable must still sound, and release cleanly.
    push_midi(engine, 0, 0x90u, 64, 100);
    CHECK(render_blocks(engine, 8).peak > 1.0e-2f);
    push_midi(engine, 0, 0x80u, 64, 0);
    (void)render_blocks(engine, 512);
    CHECK(render_block(engine).peak < 1.0e-5f);

    // Exact frame offset: silence before the note event frame.
    std::vector<float> left;
    std::vector<float> right;
    push_midi(engine, 128, 0x90u, 60, 100);
    const AudioStats offset_stats = render_block(engine, &left, &right);
    CHECK(offset_stats.finite);
    CHECK(left.size() == kBlockSize);
    for (std::size_t frame = 0; frame < 128; ++frame) {
        CHECK(std::fabs(left[frame]) < 1.0e-9f);
        CHECK(std::fabs(right[frame]) < 1.0e-9f);
    }
    float after_peak = 0.0f;
    for (std::size_t frame = 128; frame < kBlockSize; ++frame) {
        after_peak = std::max(after_peak, std::fabs(left[frame]));
        after_peak = std::max(after_peak, std::fabs(right[frame]));
    }
    CHECK(after_peak > 1.0e-3f);

    push_midi(engine, 0, 0x80u, 60, 0);
    stage_destroy(engine);
}

// ---------------------------------------------------------------------------
// Synth slot
// ---------------------------------------------------------------------------

void test_organ_reset_and_channel_key_refcounts() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    disable_piano(engine);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_SYNTH, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_SYNTH, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_ORGAN_VOLUME_DB, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_PERCUSSION, 1.0f);
    set_param(engine, STAGE_PARAM_ORGAN_LESLIE_SPEED,
              static_cast<float>(STAGE_LESLIE_SPEED_FAST));
    (void)render_blocks(engine, 24);

    // Two channels holding the same note share one tonewheel key; releasing
    // one channel must keep the other sounding.
    push_midi(engine, 0, 0x90u, 60, 100);
    push_midi(engine, 0, 0x91u, 60, 100);
    CHECK(render_blocks(engine, 4).peak > 1.0e-2f);
    push_midi(engine, 0, 0x80u, 60, 0);
    const AudioStats one_channel_left = render_blocks(engine, 4);
    CHECK(one_channel_left.finite);
    CHECK(one_channel_left.peak > 1.0e-2f);

    // Reset while notes and percussion are active must silence everything
    // immediately and must not leave a stuck key behind.
    stage_reset(engine);
    const AudioStats reset_silence = render_blocks(engine, 4);
    CHECK(reset_silence.finite);
    CHECK(reset_silence.peak < 1.0e-6f);

    const uint8_t channel_one_off[3] = {0x81u, 60u, 0u};
    CHECK(stage_push_midi(engine, 0, channel_one_off, 3));
    (void)render_blocks(engine, 8);
    CHECK(render_blocks(engine, 4).peak < 1.0e-6f);

    // A new note after reset still sounds and releases cleanly.
    push_midi(engine, 0, 0x90u, 64, 100);
    CHECK(render_blocks(engine, 6).peak > 1.0e-2f);
    push_midi(engine, 0, 0x80u, 64, 0);
    (void)render_blocks(engine, 512);
    CHECK(render_block(engine).peak < 1.0e-5f);

    stage_destroy(engine);
}

void test_organ_message_flood_and_disable_reset_cycles() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    disable_piano(engine);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_SYNTH, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_SYNTH, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_ORGAN_VOLUME_DB, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_PERCUSSION, 0.0f);
    (void)render_blocks(engine, 24);

    // More key transitions than setBfree's 1024-entry message queue in a
    // single frame must be collapsed to the net key state without corruption
    // or overflowing anything. 61 keys x (on + all-notes-off) repeated nine
    // times, then all keys held again.
    for (int cycle = 0; cycle < 9; ++cycle) {
        for (int note = 36; note <= 96; ++note) {
            push_midi(engine, 0, 0x90u, static_cast<uint8_t>(note), 100);
        }
        push_midi(engine, 0, 0xB0u, 123, 0);
    }
    for (int note = 36; note <= 96; ++note) {
        push_midi(engine, 0, 0x90u, static_cast<uint8_t>(note), 100);
    }
    const AudioStats chord = render_blocks(engine, 4);
    CHECK(chord.finite);
    CHECK(chord.peak > 1.0e-2f);
    CHECK(chord.peak <= 1.0f + 1.0e-4f);

    push_midi(engine, 0, 0xB0u, 123, 0);
    (void)render_blocks(engine, 512);
    CHECK(render_block(engine).peak < 1.0e-5f);

    // Repeated disable, reset and re-enable must never resurrect a key.
    for (int cycle = 0; cycle < 3; ++cycle) {
        push_midi(engine, 0, 0x90u, 60, 100);
        CHECK(render_blocks(engine, 4).peak > 1.0e-2f);
        set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 0.0f);
        (void)render_blocks(engine, 64);
        CHECK(render_blocks(engine, 2).peak < 1.0e-6f);
        stage_reset(engine);
        CHECK(render_blocks(engine, 2).peak < 1.0e-6f);
        set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 1.0f);
        (void)render_blocks(engine, 16);
        CHECK(render_blocks(engine, 2).peak < 1.0e-6f);
        push_midi(engine, 0, 0x80u, 60, 0);
        (void)render_blocks(engine, 2);
    }

    push_midi(engine, 0, 0x90u, 64, 100);
    CHECK(render_blocks(engine, 6).peak > 1.0e-2f);
    push_midi(engine, 0, 0x80u, 64, 0);
    (void)render_blocks(engine, 512);
    CHECK(render_block(engine).peak < 1.0e-5f);

    stage_destroy(engine);
}

void test_synth_waveforms_and_volume() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    configure_synth_only(engine);
    (void)render_blocks(engine, 24);

    float previous_rms = 0.0f;
    for (int waveform = 0; waveform <= STAGE_SYNTH_WAVE_PULSE; ++waveform) {
        set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
                  static_cast<float>(waveform));
        set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
        set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 0.0f);
        (void)render_blocks(engine, 2);
        push_midi(engine, 0, 0x90u, 60, 100);
        const AudioStats stats = render_blocks(engine, 6);
        CHECK(stats.finite);
        CHECK(stats.peak > 1.0e-3f);
        CHECK(stats.rms > 1.0e-4f);
        if (waveform > 0) {
            CHECK(std::fabs(stats.rms - previous_rms) > 1.0e-5f);
        }
        previous_rms = stats.rms;
        push_midi(engine, 0, 0x80u, 60, 0);
        const AudioStats tail = render_blocks(engine, 8);
        CHECK(tail.peak < 1.0e-5f);
    }

    // Extreme filter settings remain finite and bounded by the output stage.
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SAW));
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 20.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 1.0f);
    push_midi(engine, 0, 0x90u, 60, 127);
    const AudioStats low_cut = render_blocks(engine, 8);
    CHECK(low_cut.finite);
    CHECK(low_cut.peak <= 1.0f);

    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 20000.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.5f);
    const AudioStats high_cut = render_blocks(engine, 16);
    CHECK(high_cut.finite);
    CHECK(high_cut.peak <= 1.0f);

    // Detailed volume dB maps onto the slot gain smoother.
    set_param(engine, STAGE_PARAM_SYNTH_VOLUME_DB, -120.0f);
    (void)render_blocks(engine, 48);
    CHECK(render_blocks(engine, 4).peak < 1.0e-6f);
    set_param(engine, STAGE_PARAM_SYNTH_VOLUME_DB, 0.0f);
    (void)render_blocks(engine, 48);
    CHECK(render_blocks(engine, 4).peak > 1.0e-3f);
    push_midi(engine, 0, 0x80u, 60, 0);

    stage_destroy(engine);
}

void test_synth_triangle_contour() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    configure_synth_only(engine);
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_TRIANGLE));
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 20000.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 0.0f);
    (void)render_blocks(engine, 24);

    push_midi(engine, 0, 0x90u, 69, 127);
    (void)render_blocks(engine, 2);
    std::vector<float> left;
    std::vector<float> right;
    const AudioStats stats = render_blocks(engine, 64, &left, &right);
    CHECK(stats.finite);
    CHECK(left.size() == 64u * kBlockSize);

    double sum = 0.0;
    double sum_squares = 0.0;
    float peak = 0.0f;
    float max_jump = 0.0f;
    for (std::size_t index = 0; index < left.size(); ++index) {
        CHECK(std::isfinite(left[index]));
        sum += static_cast<double>(left[index]);
        sum_squares += static_cast<double>(left[index]) * left[index];
        peak = std::max(peak, std::fabs(left[index]));
        if (index > 0) {
            max_jump = std::max(
                max_jump, std::fabs(left[index] - left[index - 1]));
        }
    }
    const double count = static_cast<double>(left.size());
    const double mean = sum / count;
    const double rms = std::sqrt(sum_squares / count);

    // The compensated integrated triangle has no DC accumulation, keeps a
    // steady full-scale shape and stays continuous at 440 Hz.
    CHECK(std::fabs(mean) < 5.0e-3);
    CHECK(peak > 3.0e-2f);
    CHECK(rms > 0.45 * static_cast<double>(peak));
    CHECK(rms < 0.75 * static_cast<double>(peak));
    CHECK(max_jump < 0.15f * peak);

    push_midi(engine, 0, 0x80u, 69, 0);
    (void)render_blocks(engine, 4);
    stage_destroy(engine);
}

void test_synth_transpose_exact_frames_and_range() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    configure_synth_only(engine);
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SINE));
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 20000.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 0.0f);
    (void)render_blocks(engine, 24);

    auto capture_note = [&](float transpose, int blocks) {
        set_param(engine, STAGE_PARAM_SYNTH_TRANSPOSE, transpose);
        (void)render_blocks(engine, 2);
        push_midi(engine, 0, 0x90u, 60, 100);
        std::vector<float> left;
        std::vector<float> right;
        const AudioStats stats = render_blocks(engine, blocks, &left, &right);
        push_midi(engine, 0, 0x80u, 60, 0);
        (void)render_blocks(engine, 4);
        return std::pair<AudioStats, std::vector<float>>(stats, left);
    };

    const auto base = capture_note(0.0f, 32);
    CHECK(base.first.finite);
    CHECK(base.first.peak > 1.0e-3f);
    const auto octave = capture_note(12.0f, 32);
    CHECK(octave.first.finite);
    CHECK(octave.first.peak > 1.0e-3f);

    auto rising_crossings = [](const std::vector<float>& samples,
                               std::size_t begin) {
        int crossings = 0;
        for (std::size_t index = begin + 1; index < samples.size(); ++index) {
            if (samples[index - 1] <= 0.0f && samples[index] > 0.0f) {
                ++crossings;
            }
        }
        return crossings;
    };
    const int base_crossings = rising_crossings(base.second, 1);
    const int octave_crossings = rising_crossings(octave.second, 1);
    CHECK(base_crossings > 10);
    CHECK(octave_crossings > base_crossings);
    const double ratio = static_cast<double>(octave_crossings) /
                         static_cast<double>(base_crossings);
    CHECK(ratio > 1.8 && ratio < 2.2);

    // Transpose changes before note-off must not leave the original voice on.
    set_param(engine, STAGE_PARAM_SYNTH_TRANSPOSE, 12.0f);
    (void)render_blocks(engine, 2);
    push_midi(engine, 0, 0x90u, 60, 100);
    CHECK(render_blocks(engine, 4).peak > 1.0e-3f);
    set_param(engine, STAGE_PARAM_SYNTH_TRANSPOSE, -7.0f);
    (void)render_blocks(engine, 2);
    push_midi(engine, 0, 0x80u, 60, 0);
    (void)render_blocks(engine, 8);
    CHECK(render_block(engine).peak < 1.0e-5f);

    // Key range is respected.
    set_param(engine, STAGE_PARAM_SYNTH_TRANSPOSE, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_LOW, 60.0f);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_HIGH, 72.0f);
    (void)render_blocks(engine, 2);
    push_midi(engine, 0, 0x90u, 48, 100);
    CHECK(render_blocks(engine, 8).peak < 1.0e-6f);
    push_midi(engine, 0, 0x80u, 48, 0);
    push_midi(engine, 0, 0x90u, 60, 100);
    CHECK(render_blocks(engine, 4).peak > 1.0e-3f);
    push_midi(engine, 0, 0x80u, 60, 0);
    (void)render_blocks(engine, 4);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_LOW, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_HIGH, 127.0f);

    // Exact frame offset for note-on.
    std::vector<float> left;
    std::vector<float> right;
    push_midi(engine, 100, 0x90u, 60, 100);
    const AudioStats offset_on = render_block(engine, &left, &right);
    CHECK(offset_on.finite);
    for (std::size_t frame = 0; frame < 100; ++frame) {
        CHECK(std::fabs(left[frame]) < 1.0e-9f);
        CHECK(std::fabs(right[frame]) < 1.0e-9f);
    }
    float onset_peak = 0.0f;
    for (std::size_t frame = 100; frame < kBlockSize; ++frame) {
        onset_peak = std::max(onset_peak, std::fabs(left[frame]));
        onset_peak = std::max(onset_peak, std::fabs(right[frame]));
    }
    CHECK(onset_peak > 1.0e-3f);

    // Exact frame offset for note-off with zero release: audio stops on the
    // exact event frame.
    left.clear();
    right.clear();
    push_midi(engine, 64, 0x80u, 60, 0);
    const AudioStats offset_off = render_block(engine, &left, &right);
    CHECK(offset_off.finite);
    float before_peak = 0.0f;
    for (std::size_t frame = 0; frame < 64; ++frame) {
        before_peak = std::max(before_peak, std::fabs(left[frame]));
        before_peak = std::max(before_peak, std::fabs(right[frame]));
    }
    CHECK(before_peak > 1.0e-3f);
    for (std::size_t frame = 64; frame < kBlockSize; ++frame) {
        CHECK(std::fabs(left[frame]) < 1.0e-9f);
        CHECK(std::fabs(right[frame]) < 1.0e-9f);
    }

    stage_destroy(engine);
}

void test_synth_disable_and_reenable() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    configure_synth_only(engine);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 2000.0f);
    (void)render_blocks(engine, 24);

    push_midi(engine, 0, 0x90u, 60, 100);
    CHECK(render_blocks(engine, 4).peak > 1.0e-3f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 0.0f);
    (void)render_blocks(engine, 64);
    CHECK(render_blocks(engine, 4).peak < 1.0e-6f);

    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 1.0f);
    (void)render_blocks(engine, 16);
    CHECK(render_blocks(engine, 4).peak < 1.0e-6f);
    push_midi(engine, 0, 0x80u, 60, 0);

    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 5.0f);
    push_midi(engine, 0, 0x90u, 62, 100);
    CHECK(render_blocks(engine, 4).peak > 1.0e-3f);
    push_midi(engine, 0, 0x80u, 62, 0);
    (void)render_blocks(engine, 32);
    CHECK(render_block(engine).peak < 1.0e-5f);

    stage_destroy(engine);
}

// ---------------------------------------------------------------------------
// Engine routing: split, layer, legacy parameter compatibility
// ---------------------------------------------------------------------------

void test_split_and_layer() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    disable_piano(engine);
    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_ORGAN_VOLUME_DB, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_VOLUME_DB, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SINE));
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 12000.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 0.0f);

    // Split: synth on the lower side, organ on the upper side.
    set_param(engine, STAGE_PARAM_ORGAN_KEY_LOW, 60.0f);
    set_param(engine, STAGE_PARAM_ORGAN_KEY_HIGH, 96.0f);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_LOW, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_HIGH, 59.0f);
    (void)render_blocks(engine, 24);

    push_midi(engine, 0, 0x90u, 48, 100);
    const AudioStats lower = render_blocks(engine, 8);
    CHECK(lower.finite);
    CHECK(lower.peak > 1.0e-3f);
    push_midi(engine, 0, 0x80u, 48, 0);
    (void)render_blocks(engine, 8);

    push_midi(engine, 0, 0x90u, 72, 100);
    const AudioStats upper = render_blocks(engine, 8);
    CHECK(upper.finite);
    CHECK(upper.peak > 1.0e-2f);
    push_midi(engine, 0, 0x80u, 72, 0);
    (void)render_blocks(engine, 512);
    CHECK(render_block(engine).peak < 1.0e-5f);

    // Layer: both slots cover the full keyboard and sound together.
    set_param(engine, STAGE_PARAM_ORGAN_KEY_LOW, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_KEY_HIGH, 127.0f);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_LOW, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_HIGH, 127.0f);
    (void)render_blocks(engine, 4);

    std::vector<float> layered_left;
    std::vector<float> layered_right;
    push_midi(engine, 0, 0x90u, 60, 100);
    const AudioStats layered =
        render_blocks(engine, 8, &layered_left, &layered_right);
    CHECK(layered.finite);
    CHECK(layered.peak > 1.0e-2f);

    // Remove the synth voice while the organ note remains held; the output
    // must change by a clearly audible amount.
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 0.0f);
    (void)render_blocks(engine, 32);
    std::vector<float> organ_left;
    std::vector<float> organ_right;
    const AudioStats organ_only =
        render_blocks(engine, 8, &organ_left, &organ_right);
    CHECK(organ_only.finite);
    CHECK(organ_only.peak > 1.0e-2f);
    CHECK(rms_difference(layered_left, organ_left) > 5.0e-3f);
    CHECK(rms_difference(layered_right, organ_right) > 5.0e-3f);
    push_midi(engine, 0, 0x80u, 60, 0);

    // Legacy per-slot parameters remain synchronized with the new details.
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_ORGAN, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_ORGAN, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_SYNTH, 1.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_SYNTH, 0.7f);
    (void)render_blocks(engine, 24);
    push_midi(engine, 0, 0x90u, 60, 100);
    CHECK(render_blocks(engine, 4).peak > 1.0e-3f);
    push_midi(engine, 0, 0x80u, 60, 0);
    (void)render_blocks(engine, 4);

    set_param(engine, STAGE_PARAM_SLOT_ENABLE_ORGAN, 1.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_ORGAN, 0.7f);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_SYNTH, 0.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_SYNTH, 0.0f);
    (void)render_blocks(engine, 24);
    push_midi(engine, 0, 0x90u, 60, 100);
    CHECK(render_blocks(engine, 6).peak > 1.0e-2f);
    push_midi(engine, 0, 0x80u, 60, 0);

    stage_destroy(engine);
}

void test_three_slot_layer_and_parameter_ids() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    // Every new organ/synth parameter id is accepted; just past the enum is
    // not.
    for (uint32_t id = STAGE_PARAM_ORGAN_ENABLE;
         id <= STAGE_PARAM_ORGAN_LESLIE_SPEED; ++id) {
        const float value = (id == STAGE_PARAM_ORGAN_ENABLE) ? 1.0f : 0.0f;
        CHECK(stage_set_param(engine, id, value));
    }
    for (uint32_t id = STAGE_PARAM_SYNTH_ENABLE;
         id <= STAGE_PARAM_SYNTH_LFO_CUTOFF_DEPTH; ++id) {
        const float value = (id == STAGE_PARAM_SYNTH_ENABLE) ? 1.0f : 0.0f;
        CHECK(stage_set_param(engine, id, value));
    }
    CHECK(!stage_set_param(engine, STAGE_PARAM_COUNT, 0.0f));
    CHECK(!stage_set_param(engine, STAGE_PARAM_ORGAN_LESLIE_SPEED + 1, 0.0f));
    CHECK(!stage_set_param(engine, STAGE_PARAM_SYNTH_LFO_CUTOFF_DEPTH + 1, 0.0f));

    // Restore playable settings for all three slots (piano uses fallback).
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_PIANO, 1.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_PIANO, 0.5f);
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_ORGAN, 1.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_ORGAN, 0.7f);
    set_param(engine, STAGE_PARAM_ORGAN_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_ORGAN_VOLUME_DB, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_TRANSPOSE, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_KEY_LOW, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_KEY_HIGH, 127.0f);
    const float default_drawbars[9] = {8.0f, 8.0f, 6.0f, 0.0f, 0.0f,
                                       0.0f, 0.0f, 0.0f, 0.0f};
    for (int drawbar = 0; drawbar < 9; ++drawbar) {
        const auto id = static_cast<StageParamId>(
            static_cast<uint32_t>(STAGE_PARAM_ORGAN_DRAWBAR_0) +
            static_cast<uint32_t>(drawbar));
        set_param(engine, id, default_drawbars[drawbar]);
    }
    set_param(engine, STAGE_PARAM_ORGAN_PERCUSSION, 0.0f);
    set_param(engine, STAGE_PARAM_ORGAN_LESLIE_SPEED,
              static_cast<float>(STAGE_LESLIE_SPEED_SLOW));
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_SYNTH, 1.0f);
    set_param(engine, STAGE_PARAM_SLOT_VOLUME_SYNTH, 0.7f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_VOLUME_DB, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_LOW, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_KEY_HIGH, 127.0f);
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_TRIANGLE));
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 8000.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.2f);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 5.0f);
    (void)render_blocks(engine, 24);

    std::vector<float> all_left;
    std::vector<float> all_right;
    push_midi(engine, 0, 0x90u, 60, 100);
    const AudioStats all_three =
        render_blocks(engine, 8, &all_left, &all_right);
    CHECK(all_three.finite);
    CHECK(all_three.peak > 1.0e-2f);

    // Leave only the organ sounding while its note is still held.
    set_param(engine, STAGE_PARAM_SLOT_ENABLE_PIANO, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ENABLE, 0.0f);
    (void)render_blocks(engine, 32);
    std::vector<float> organ_left;
    std::vector<float> organ_right;
    const AudioStats organ_only =
        render_blocks(engine, 8, &organ_left, &organ_right);
    CHECK(organ_only.finite);
    CHECK(organ_only.peak > 1.0e-2f);
    CHECK(rms_difference(all_left, organ_left) > 5.0e-3f);
    CHECK(rms_difference(all_right, organ_right) > 5.0e-3f);

    push_midi(engine, 0, 0x80u, 60, 0);
    stage_reset(engine);
    const AudioStats reset_silence = render_blocks(engine, 2);
    CHECK(reset_silence.finite);
    CHECK(reset_silence.peak < 1.0e-6f);

    stage_destroy(engine);
}

void test_synth_osc2_unison_and_smoothing() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    configure_synth_only(engine);
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SINE));
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 20000.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 0.0f);
    (void)render_blocks(engine, 16);

    auto capture = [&](std::vector<float>* left, std::vector<float>* right) {
        stage_reset(engine);
        (void)render_blocks(engine, 2);
        push_midi(engine, 0, 0x90u, 60, 100);
        const AudioStats stats = render_blocks(engine, 8, left, right);
        push_midi(engine, 0, 0x80u, 60, 0);
        (void)render_blocks(engine, 2);
        return stats;
    };

    // Osc 2 waveform selection and mix are live and deterministic.
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_MIX, 0.0f);
    std::vector<float> base_left;
    std::vector<float> base_right;
    const AudioStats base = capture(&base_left, &base_right);
    CHECK(base.finite);
    CHECK(base.peak > 1.0e-3f);
    CHECK(rms_difference(base_left, base_right) < 1.0e-7f);

    set_param(engine, STAGE_PARAM_SYNTH_OSC2_MIX, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_SEMITONES, 7.0f);
    float previous_rms = 0.0f;
    for (int waveform = 0; waveform <= STAGE_SYNTH_WAVE_PULSE; ++waveform) {
        set_param(engine, STAGE_PARAM_SYNTH_OSC2_WAVEFORM,
                  static_cast<float>(waveform));
        std::vector<float> left;
        std::vector<float> right;
        const AudioStats stats = capture(&left, &right);
        CHECK(stats.finite);
        CHECK(stats.peak > 1.0e-3f);
        if (waveform > 0) {
            CHECK(std::fabs(stats.rms - previous_rms) > 1.0e-5f);
        }
        previous_rms = stats.rms;
        CHECK(rms_difference(base_left, left) > 1.0e-3f);
    }

    // Unison spreads voices across stereo and detunes them.
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SAW));
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_MIX, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_UNISON_VOICES, 3.0f);
    set_param(engine, STAGE_PARAM_SYNTH_UNISON_DETUNE, 0.8f);
    std::vector<float> wide_left;
    std::vector<float> wide_right;
    const AudioStats wide = capture(&wide_left, &wide_right);
    CHECK(wide.finite);
    CHECK(wide.peak > 1.0e-3f);
    CHECK(rms_difference(wide_left, wide_right) > 1.0e-4f);

    set_param(engine, STAGE_PARAM_SYNTH_UNISON_VOICES, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_UNISON_DETUNE, 0.0f);
    std::vector<float> mono_left;
    std::vector<float> mono_right;
    const AudioStats mono = capture(&mono_left, &mono_right);
    CHECK(mono.finite);
    CHECK(rms_difference(mono_left, mono_right) < 1.0e-7f);

    // Smoothed continuous changes while a note is held stay finite and
    // bounded (no zipper step / resonance blow-up).
    stage_reset(engine);
    (void)render_blocks(engine, 2);
    push_midi(engine, 0, 0x90u, 60, 110);
    (void)render_blocks(engine, 4);
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 180.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_MIX, 0.9f);
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_SEMITONES, -17.0f);
    set_param(engine, STAGE_PARAM_SYNTH_UNISON_DETUNE, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_DRIVE, 1.0f);
    const AudioStats swept = render_blocks(engine, 16);
    CHECK(swept.finite);
    CHECK(swept.peak <= 1.0f + 1.0e-4f);
    push_midi(engine, 0, 0x80u, 60, 0);

    stage_destroy(engine);
}

void test_synth_filter_stability_high_resonance_and_drive() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    configure_synth_only(engine);
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SAW));
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SQUARE));
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_MIX, 0.8f);
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_SEMITONES, -12.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_DRIVE, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_FILTER_ENV_AMOUNT, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_FILTER_ENV_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_FILTER_ENV_DECAY_MS, 30.0f);
    set_param(engine, STAGE_PARAM_SYNTH_FILTER_ENV_SUSTAIN, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_FILTER_ENV_RELEASE_MS, 10.0f);
    set_param(engine, STAGE_PARAM_SYNTH_UNISON_VOICES, 4.0f);
    set_param(engine, STAGE_PARAM_SYNTH_UNISON_DETUNE, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_VELOCITY_SENS, 1.0f);
    set_param(engine, STAGE_PARAM_SYNTH_LFO_RATE_HZ, 20.0f);
    set_param(engine, STAGE_PARAM_SYNTH_LFO_PITCH_SEMITONES, 12.0f);
    set_param(engine, STAGE_PARAM_SYNTH_LFO_CUTOFF_DEPTH, 1.0f);
    (void)render_blocks(engine, 16);

    for (int note = 36; note <= 84; note += 6) {
        push_midi(engine, 0, 0x90u, static_cast<uint8_t>(note), 127);
    }
    const float cutoffs[] = {20.0f, 120.0f, 800.0f, 4000.0f, 20000.0f};
    for (float cutoff : cutoffs) {
        set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, cutoff);
        set_param(engine, STAGE_PARAM_SYNTH_RESONANCE,
                  cutoff < 100.0f ? 1.0f : 0.985f);
        const AudioStats stats = render_blocks(engine, 32);
        CHECK(stats.finite);
        CHECK(stats.peak <= 1.0f + 1.0e-4f);
        CHECK(stats.rms < 2.0f);
    }
    stage_reset(engine);
    const AudioStats reset_stats = render_blocks(engine, 4);
    CHECK(reset_stats.finite);
    CHECK(reset_stats.peak < 1.0e-6f);

    stage_destroy(engine);
}

void test_synth_velocity_envelope_and_lfo() {
    auto render_scenario = [&](auto&& configure,
                               std::vector<float>& left_out,
                               std::vector<float>& right_out,
                               int blocks) {
        StageEngine* engine = stage_create(kSampleRate, kBlockSize);
        CHECK(engine != nullptr);
        configure_synth_only(engine);
        set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
                  static_cast<float>(STAGE_SYNTH_WAVE_SAW));
        set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
        set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 5.0f);
        configure(engine);
        (void)render_blocks(engine, 24);
        push_midi(engine, 0, 0x90u, 60, 100);
        const AudioStats stats =
            render_blocks(engine, blocks, &left_out, &right_out);
        CHECK(stats.finite);
        push_midi(engine, 0, 0x80u, 60, 0);
        (void)render_blocks(engine, 8);
        stage_destroy(engine);
        return stats;
    };

    // Velocity sensitivity shapes both level and filter cutoff.
    auto render_velocity = [&](float sensitivity, uint8_t velocity) {
        StageEngine* engine = stage_create(kSampleRate, kBlockSize);
        CHECK(engine != nullptr);
        configure_synth_only(engine);
        set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
                  static_cast<float>(STAGE_SYNTH_WAVE_SAW));
        set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 1800.0f);
        set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.1f);
        set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
        set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 5.0f);
        set_param(engine, STAGE_PARAM_SYNTH_VELOCITY_SENS, sensitivity);
        (void)render_blocks(engine, 24);
        push_midi(engine, 0, 0x90u, 60, velocity);
        const AudioStats stats = render_blocks(engine, 8);
        CHECK(stats.finite);
        stage_destroy(engine);
        return stats;
    };
    const AudioStats insensitive = render_velocity(0.0f, 30);
    const AudioStats soft = render_velocity(1.0f, 30);
    const AudioStats loud = render_velocity(1.0f, 120);
    CHECK(loud.rms > soft.rms * 1.5f);
    CHECK(soft.rms < insensitive.rms * 0.8f);
    CHECK(loud.rms > insensitive.rms * 0.8f);

    // Dedicated filter envelope: bright attack decays to a dark sustain.
    StageEngine* env_engine = stage_create(kSampleRate, kBlockSize);
    CHECK(env_engine != nullptr);
    configure_synth_only(env_engine);
    set_param(env_engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SAW));
    set_param(env_engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 250.0f);
    set_param(env_engine, STAGE_PARAM_SYNTH_RESONANCE, 0.0f);
    set_param(env_engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(env_engine, STAGE_PARAM_SYNTH_RELEASE_MS, 5.0f);
    set_param(env_engine, STAGE_PARAM_SYNTH_VELOCITY_SENS, 0.0f);
    set_param(env_engine, STAGE_PARAM_SYNTH_FILTER_ENV_AMOUNT, 1.0f);
    set_param(env_engine, STAGE_PARAM_SYNTH_FILTER_ENV_ATTACK_MS, 0.0f);
    set_param(env_engine, STAGE_PARAM_SYNTH_FILTER_ENV_DECAY_MS, 80.0f);
    set_param(env_engine, STAGE_PARAM_SYNTH_FILTER_ENV_SUSTAIN, 0.0f);
    set_param(env_engine, STAGE_PARAM_SYNTH_FILTER_ENV_RELEASE_MS, 20.0f);
    (void)render_blocks(env_engine, 16);
    push_midi(env_engine, 0, 0x90u, 60, 100);
    const AudioStats early = render_blocks(env_engine, 2);
    (void)render_blocks(env_engine, 120);
    const AudioStats late = render_blocks(env_engine, 4);
    CHECK(early.finite && late.finite);
    CHECK(early.rms > late.rms * 1.5f);
    push_midi(env_engine, 0, 0x80u, 60, 0);
    (void)render_blocks(env_engine, 8);
    stage_destroy(env_engine);

    // LFO pitch vibrato and cutoff modulation audibly change the output.
    std::vector<float> base_left;
    std::vector<float> base_right;
    (void)render_scenario(
        [&](StageEngine* engine) {
            set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 6000.0f);
            set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.1f);
            set_param(engine, STAGE_PARAM_SYNTH_VELOCITY_SENS, 0.0f);
        },
        base_left, base_right, 8);

    std::vector<float> vibrato_left;
    std::vector<float> vibrato_right;
    (void)render_scenario(
        [&](StageEngine* engine) {
            set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 6000.0f);
            set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.1f);
            set_param(engine, STAGE_PARAM_SYNTH_VELOCITY_SENS, 0.0f);
            set_param(engine, STAGE_PARAM_SYNTH_LFO_RATE_HZ, 6.0f);
            set_param(engine, STAGE_PARAM_SYNTH_LFO_PITCH_SEMITONES, 2.0f);
        },
        vibrato_left, vibrato_right, 8);
    CHECK(rms_difference(base_left, vibrato_left) > 1.0e-3f);

    std::vector<float> lfo_cutoff_left;
    std::vector<float> lfo_cutoff_right;
    (void)render_scenario(
        [&](StageEngine* engine) {
            set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 1200.0f);
            set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.2f);
            set_param(engine, STAGE_PARAM_SYNTH_VELOCITY_SENS, 0.0f);
            set_param(engine, STAGE_PARAM_SYNTH_LFO_RATE_HZ, 5.0f);
            set_param(engine, STAGE_PARAM_SYNTH_LFO_CUTOFF_DEPTH, 0.8f);
        },
        lfo_cutoff_left, lfo_cutoff_right, 8);

    std::vector<float> no_lfo_cutoff_left;
    std::vector<float> no_lfo_cutoff_right;
    (void)render_scenario(
        [&](StageEngine* engine) {
            set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 1200.0f);
            set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.2f);
            set_param(engine, STAGE_PARAM_SYNTH_VELOCITY_SENS, 0.0f);
        },
        no_lfo_cutoff_left, no_lfo_cutoff_right, 8);
    CHECK(rms_difference(no_lfo_cutoff_left, lfo_cutoff_left) > 1.0e-3f);
}

void test_synth_reset_and_panic_clean_state() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    configure_synth_only(engine);
    set_param(engine, STAGE_PARAM_SYNTH_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SAW));
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_WAVEFORM,
              static_cast<float>(STAGE_SYNTH_WAVE_SQUARE));
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_MIX, 0.45f);
    set_param(engine, STAGE_PARAM_SYNTH_OSC2_SEMITONES, 7.0f);
    set_param(engine, STAGE_PARAM_SYNTH_UNISON_VOICES, 3.0f);
    set_param(engine, STAGE_PARAM_SYNTH_UNISON_DETUNE, 0.8f);
    set_param(engine, STAGE_PARAM_SYNTH_CUTOFF_HZ, 3200.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RESONANCE, 0.8f);
    set_param(engine, STAGE_PARAM_SYNTH_DRIVE, 0.7f);
    set_param(engine, STAGE_PARAM_SYNTH_ATTACK_MS, 0.0f);
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 15.0f);
    set_param(engine, STAGE_PARAM_SYNTH_FILTER_ENV_AMOUNT, 0.8f);
    set_param(engine, STAGE_PARAM_SYNTH_FILTER_ENV_DECAY_MS, 120.0f);
    set_param(engine, STAGE_PARAM_SYNTH_FILTER_ENV_SUSTAIN, 0.2f);
    set_param(engine, STAGE_PARAM_SYNTH_LFO_RATE_HZ, 7.0f);
    set_param(engine, STAGE_PARAM_SYNTH_LFO_PITCH_SEMITONES, 1.5f);
    set_param(engine, STAGE_PARAM_SYNTH_LFO_CUTOFF_DEPTH, 0.5f);
    (void)render_blocks(engine, 24);

    auto capture_fresh_note = [&](std::vector<float>& left,
                                  std::vector<float>& right) {
        stage_reset(engine);
        (void)render_blocks(engine, 2);
        push_midi(engine, 0, 0x90u, 60, 100);
        const AudioStats stats = render_blocks(engine, 8, &left, &right);
        CHECK(stats.finite);
        CHECK(stats.peak > 1.0e-3f);
        return stats;
    };

    std::vector<float> first_left;
    std::vector<float> first_right;
    const AudioStats first = capture_fresh_note(first_left, first_right);
    CHECK(first.finite);
    push_midi(engine, 0, 0x80u, 60, 0);
    (void)render_blocks(engine, 4);

    // A held chord with long tails is cleared immediately by stage_reset().
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 4000.0f);
    (void)render_blocks(engine, 4);
    push_midi(engine, 0, 0x90u, 60, 100);
    push_midi(engine, 0, 0x90u, 64, 100);
    push_midi(engine, 0, 0x90u, 67, 100);
    CHECK(render_blocks(engine, 8).peak > 1.0e-2f);
    stage_reset(engine);
    const AudioStats immediate = render_blocks(engine, 2);
    CHECK(immediate.finite);
    CHECK(immediate.peak < 1.0e-6f);

    std::vector<float> second_left;
    std::vector<float> second_right;
    const AudioStats second = capture_fresh_note(second_left, second_right);
    CHECK(second.finite);
    CHECK(rms_difference(first_left, second_left) < 1.0e-6f);
    CHECK(rms_difference(first_right, second_right) < 1.0e-6f);

    // Panic All Notes Off (CC123) releases and silences the synth cleanly.
    set_param(engine, STAGE_PARAM_SYNTH_RELEASE_MS, 5.0f);
    (void)render_blocks(engine, 4);
    push_midi(engine, 0, 0x90u, 60, 100);
    push_midi(engine, 0, 0x90u, 67, 100);
    CHECK(render_blocks(engine, 4).peak > 1.0e-3f);
    push_midi(engine, 0, 0xB0u, 123, 0);
    (void)render_blocks(engine, 64);
    const AudioStats silent = render_blocks(engine, 4);
    CHECK(silent.finite);
    CHECK(silent.peak < 1.0e-5f);

    stage_destroy(engine);
}

} // namespace

int main() {
    test_organ_renders_and_controls();
    test_organ_transpose_range_enable_and_offsets();
    test_organ_reset_and_channel_key_refcounts();
    test_organ_message_flood_and_disable_reset_cycles();
    test_synth_waveforms_and_volume();
    test_synth_triangle_contour();
    test_synth_transpose_exact_frames_and_range();
    test_synth_disable_and_reenable();
    test_synth_osc2_unison_and_smoothing();
    test_synth_filter_stability_high_resonance_and_drive();
    test_synth_velocity_envelope_and_lfo();
    test_synth_reset_and_panic_clean_state();
    test_split_and_layer();
    test_three_slot_layer_and_parameter_ids();

    std::puts("all openstage organ/synth slot tests passed");
    return EXIT_SUCCESS;
}
