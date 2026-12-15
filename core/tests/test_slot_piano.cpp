// SPDX-License-Identifier: GPL-3.0-or-later

#include "openstage/stage_dsp.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#ifndef OPENSTAGE_TEST_FIXTURE_DIR
#define OPENSTAGE_TEST_FIXTURE_DIR "fixtures"
#endif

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
constexpr uint32_t kHotSwapBlockSize = 512;
constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------------------
// Temporary directory and WAV generation helpers
// ---------------------------------------------------------------------------

class TempDir {
public:
    TempDir() {
        const auto stamp = std::chrono::steady_clock::now()
                               .time_since_epoch()
                               .count();
#if defined(_WIN32)
        const long process_id = static_cast<long>(_getpid());
#else
        const long process_id = static_cast<long>(getpid());
#endif
        path_ = std::filesystem::temp_directory_path() /
                ("openstage_slot_piano_" + std::to_string(process_id) + "_" +
                 std::to_string(stamp));
        std::filesystem::create_directories(path_);
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

void write_u16(std::ofstream& out, uint16_t value) {
    out.put(static_cast<char>(value & 0xFFu));
    out.put(static_cast<char>((value >> 8) & 0xFFu));
}

void write_u32(std::ofstream& out, uint32_t value) {
    out.put(static_cast<char>(value & 0xFFu));
    out.put(static_cast<char>((value >> 8) & 0xFFu));
    out.put(static_cast<char>((value >> 16) & 0xFFu));
    out.put(static_cast<char>((value >> 24) & 0xFFu));
}

void write_pcm16_wav(const std::filesystem::path& path, double sample_rate,
                     double frequency, double seconds, double amplitude) {
    const uint32_t sample_rate_u = static_cast<uint32_t>(sample_rate);
    const uint32_t frame_count =
        static_cast<uint32_t>(sample_rate * seconds);
    const uint16_t channels = 1;
    const uint16_t bits_per_sample = 16;
    const uint32_t bytes_per_sample = bits_per_sample / 8;
    const uint32_t data_size =
        frame_count * channels * bytes_per_sample;

    std::ofstream out(path, std::ios::binary);
    if (!out) {
        throw std::runtime_error("failed to create test WAV file");
    }

    out.write("RIFF", 4);
    write_u32(out, 36 + data_size);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    write_u32(out, 16);
    write_u16(out, 1); // PCM
    write_u16(out, channels);
    write_u32(out, sample_rate_u);
    write_u32(out, sample_rate_u * channels * bytes_per_sample);
    write_u16(out, static_cast<uint16_t>(channels * bytes_per_sample));
    write_u16(out, bits_per_sample);
    out.write("data", 4);
    write_u32(out, data_size);

    const double scale = 32767.0 * amplitude;
    for (uint32_t frame = 0; frame < frame_count; ++frame) {
        const double t = static_cast<double>(frame) / sample_rate;
        const double value =
            scale * std::sin(2.0 * kPi * frequency * t);
        const auto sample = static_cast<int16_t>(std::lround(value));
        write_u16(out, static_cast<uint16_t>(sample));
    }

    if (!out) {
        throw std::runtime_error("failed to write test WAV file");
    }
}

std::filesystem::path prepare_instrument(const std::filesystem::path& dir,
                                         double frequency) {
    std::filesystem::create_directories(dir);
    const std::filesystem::path fixture =
        std::filesystem::path(OPENSTAGE_TEST_FIXTURE_DIR) / "minimal.sfz";
    const std::filesystem::path sfz = dir / "minimal.sfz";
    std::filesystem::copy_file(fixture, sfz,
                               std::filesystem::copy_options::overwrite_existing);
    write_pcm16_wav(dir / "sine.wav", kSampleRate, frequency, 0.1, 0.5);
    return sfz;
}

// ---------------------------------------------------------------------------
// Audio helpers
// ---------------------------------------------------------------------------

float process_blocks(StageEngine* engine, int blocks, uint32_t block_size) {
    std::array<float, kHotSwapBlockSize> left{};
    std::array<float, kHotSwapBlockSize> right{};
    float peak = 0.0f;

    for (int block = 0; block < blocks; ++block) {
        stage_process(engine, left.data(), right.data(), block_size);
        for (uint32_t frame = 0; frame < block_size; ++frame) {
            CHECK(std::isfinite(left[frame]));
            CHECK(std::isfinite(right[frame]));
            peak = std::max(peak, std::fabs(left[frame]));
            peak = std::max(peak, std::fabs(right[frame]));
        }
    }

    return peak;
}

float process_one_block(StageEngine* engine, uint32_t block_size) {
    return process_blocks(engine, 1, block_size);
}

void set_full_piano_params(StageEngine* engine) {
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_ENABLE_PIANO, 1.0f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_VOLUME_PIANO, 0.7f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_TRANSPOSE_PIANO, 0.0f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_KEY_LOW_PIANO, 0.0f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_KEY_HIGH_PIANO, 127.0f));

    // The engine's fallback synthesis also feeds the organ and synth slots.
    // Tests here exercise the SFZ piano alone, so mute the other slots and
    // let their gain smoothers settle before producing any notes.
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_ENABLE_ORGAN, 0.0f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_ENABLE_SYNTH, 0.0f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_VOLUME_ORGAN, 0.0f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_VOLUME_SYNTH, 0.0f));
    process_blocks(engine, 32, kBlockSize);
}

const uint8_t kNoteOn60[3] = {0x90, 60, 100};
const uint8_t kNoteOff60[3] = {0x80, 60, 0};
const uint8_t kNoteOn61[3] = {0x90, 61, 100};
const uint8_t kNoteOff61[3] = {0x80, 61, 0};

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

void test_load_and_render() {
    TempDir temp;
    const auto sfz = prepare_instrument(temp.path() / "a", 440.0);

    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    CHECK(stage_load_sfz(engine, sfz.c_str()) == STAGE_OK);
    set_full_piano_params(engine);

    CHECK(stage_push_midi(engine, 0, kNoteOn60, 3));
    const float peak = process_blocks(engine, 16, kBlockSize);
    CHECK(peak > 1.0e-3f);

    CHECK(stage_push_midi(engine, 0, kNoteOff60, 3));
    process_blocks(engine, 64, kBlockSize);
    const float tail = process_one_block(engine, kBlockSize);
    CHECK(tail < 1.0e-4f);

    stage_destroy(engine);
}

void test_transpose_note_off() {
    TempDir temp;
    const auto sfz = prepare_instrument(temp.path() / "a", 440.0);

    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    CHECK(stage_load_sfz(engine, sfz.c_str()) == STAGE_OK);
    set_full_piano_params(engine);

    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_TRANSPOSE_PIANO, 12.0f));
    CHECK(stage_push_midi(engine, 0, kNoteOn60, 3));
    const float peak = process_blocks(engine, 8, kBlockSize);
    CHECK(peak > 1.0e-3f);

    // Change the transpose before releasing the key. The note-off must use
    // the transposed note that was actually started (72), otherwise the
    // looping sample keeps sounding forever.
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_TRANSPOSE_PIANO, -7.0f));
    CHECK(stage_push_midi(engine, 0, kNoteOff60, 3));
    process_blocks(engine, 128, kBlockSize);

    const float tail = process_one_block(engine, kBlockSize);
    CHECK(tail < 1.0e-4f);

    stage_destroy(engine);
}

void test_key_range() {
    TempDir temp;
    const auto sfz = prepare_instrument(temp.path() / "a", 440.0);

    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    CHECK(stage_load_sfz(engine, sfz.c_str()) == STAGE_OK);
    set_full_piano_params(engine);

    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_KEY_LOW_PIANO, 60.0f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_KEY_HIGH_PIANO, 60.0f));

    CHECK(stage_push_midi(engine, 0, kNoteOn61, 3));
    const float filtered = process_blocks(engine, 8, kBlockSize);
    CHECK(filtered < 1.0e-6f);
    CHECK(stage_push_midi(engine, 0, kNoteOff61, 3));

    CHECK(stage_push_midi(engine, 0, kNoteOn60, 3));
    const float in_range = process_blocks(engine, 8, kBlockSize);
    CHECK(in_range > 1.0e-3f);

    CHECK(stage_push_midi(engine, 0, kNoteOff60, 3));
    process_blocks(engine, 64, kBlockSize);

    stage_destroy(engine);
}

void test_enable_and_volume() {
    TempDir temp;
    const auto sfz = prepare_instrument(temp.path() / "a", 440.0);

    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    CHECK(stage_load_sfz(engine, sfz.c_str()) == STAGE_OK);
    set_full_piano_params(engine);

    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_ENABLE_PIANO, 0.0f));
    CHECK(stage_push_midi(engine, 0, kNoteOn60, 3));
    process_blocks(engine, 32, kBlockSize);
    CHECK(process_one_block(engine, kBlockSize) < 1.0e-4f);

    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_ENABLE_PIANO, 1.0f));
    process_blocks(engine, 32, kBlockSize);
    CHECK(process_one_block(engine, kBlockSize) > 1.0e-3f);

    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_VOLUME_PIANO, 0.0f));
    process_blocks(engine, 32, kBlockSize);
    CHECK(process_one_block(engine, kBlockSize) < 1.0e-4f);

    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_VOLUME_PIANO, 0.7f));
    process_blocks(engine, 32, kBlockSize);
    CHECK(process_one_block(engine, kBlockSize) > 1.0e-3f);

    CHECK(stage_push_midi(engine, 0, kNoteOff60, 3));
    process_blocks(engine, 64, kBlockSize);

    stage_destroy(engine);
}

void test_sustain_pedal() {
    TempDir temp;
    const auto sfz = prepare_instrument(temp.path() / "a", 440.0);

    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    CHECK(stage_load_sfz(engine, sfz.c_str()) == STAGE_OK);
    set_full_piano_params(engine);

    const uint8_t pedal_down[3] = {0xB0, 64, 127};
    const uint8_t pedal_up[3] = {0xB0, 64, 0};

    CHECK(stage_push_midi(engine, 0, pedal_down, 3));
    CHECK(stage_push_midi(engine, 0, kNoteOn60, 3));
    process_blocks(engine, 8, kBlockSize);

    CHECK(stage_push_midi(engine, 0, kNoteOff60, 3));
    process_blocks(engine, 32, kBlockSize);
    CHECK(process_one_block(engine, kBlockSize) > 1.0e-3f);

    CHECK(stage_push_midi(engine, 0, pedal_up, 3));
    process_blocks(engine, 128, kBlockSize);
    CHECK(process_one_block(engine, kBlockSize) < 1.0e-4f);

    stage_destroy(engine);
}

void test_pitch_wheel() {
    TempDir temp;
    const auto sfz = prepare_instrument(temp.path() / "a", 440.0);

    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    CHECK(stage_load_sfz(engine, sfz.c_str()) == STAGE_OK);
    set_full_piano_params(engine);

    CHECK(stage_push_midi(engine, 0, kNoteOn60, 3));
    process_blocks(engine, 4, kBlockSize);

    const uint8_t pitch_up[3] = {0xE0, 0x7F, 0x7F};
    CHECK(stage_push_midi(engine, 0, pitch_up, 3));
    const float peak = process_blocks(engine, 4, kBlockSize);
    CHECK(peak > 1.0e-3f);

    CHECK(stage_push_midi(engine, 0, kNoteOff60, 3));
    process_blocks(engine, 64, kBlockSize);

    stage_destroy(engine);
}

void test_failed_load_keeps_previous() {
    TempDir temp;
    const auto sfz = prepare_instrument(temp.path() / "a", 440.0);

    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);
    CHECK(stage_load_sfz(engine, sfz.c_str()) == STAGE_OK);
    set_full_piano_params(engine);

    // A failed load must not unpublish the working instrument.
    CHECK(stage_load_sfz(engine, "/__openstage_missing__/bad.sfz") ==
          STAGE_ERROR_IO);

    CHECK(stage_push_midi(engine, 0, kNoteOn60, 3));
    CHECK(process_blocks(engine, 8, kBlockSize) > 1.0e-3f);
    CHECK(stage_push_midi(engine, 0, kNoteOff60, 3));
    process_blocks(engine, 64, kBlockSize);

    stage_destroy(engine);
}

void test_hot_swap() {
    TempDir temp;
    const auto sfz_a = prepare_instrument(temp.path() / "a", 440.0);
    const auto sfz_b = prepare_instrument(temp.path() / "b", 880.0);

    StageEngine* engine = stage_create(kSampleRate, kHotSwapBlockSize);
    CHECK(engine != nullptr);
    CHECK(stage_load_sfz(engine, sfz_a.c_str()) == STAGE_OK);
    set_full_piano_params(engine);

    std::atomic<bool> stop{false};
    std::atomic<bool> audio_ready{false};
    std::atomic<bool> finite{true};
    std::atomic<bool> saw_audio{false};
    std::atomic<std::uint64_t> blocks_processed{0};

    std::thread audio_thread([&] {
        std::array<float, kHotSwapBlockSize> left{};
        std::array<float, kHotSwapBlockSize> right{};
        audio_ready.store(true, std::memory_order_release);

        while (!stop.load(std::memory_order_acquire)) {
            stage_process(engine, left.data(), right.data(),
                          kHotSwapBlockSize);
            for (uint32_t frame = 0; frame < kHotSwapBlockSize; ++frame) {
                if (!std::isfinite(left[frame]) ||
                    !std::isfinite(right[frame])) {
                    finite.store(false, std::memory_order_relaxed);
                }
                if (std::fabs(left[frame]) > 1.0e-4f ||
                    std::fabs(right[frame]) > 1.0e-4f) {
                    saw_audio.store(true, std::memory_order_relaxed);
                }
            }
            blocks_processed.fetch_add(1, std::memory_order_relaxed);
        }
    });

    while (!audio_ready.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    constexpr int kSwapCount = 32;
    for (int index = 0; index < kSwapCount; ++index) {
        const std::filesystem::path& sfz =
            (index % 2 == 0) ? sfz_b : sfz_a;
        CHECK(stage_load_sfz(engine, sfz.c_str()) == STAGE_OK);

        CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_TRANSPOSE_PIANO,
                              static_cast<float>((index % 7) - 3)));
        CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_VOLUME_PIANO,
                              0.5f + 0.1f * static_cast<float>(index % 3)));

        const auto note = static_cast<uint8_t>(60 + (index % 12));
        const uint8_t note_on[3] = {0x90, note, 100};
        const uint8_t note_off[3] = {0x80, note, 0};
        CHECK(stage_push_midi(engine, 0, note_on, 3));
        CHECK(stage_push_midi(engine, 128, note_off, 3));

        std::this_thread::sleep_for(std::chrono::milliseconds(7));
    }

    const uint8_t all_notes_off[3] = {0xB0, 123, 0};
    CHECK(stage_push_midi(engine, 0, all_notes_off, 3));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    stop.store(true, std::memory_order_release);
    audio_thread.join();

    CHECK(finite.load(std::memory_order_relaxed));
    CHECK(saw_audio.load(std::memory_order_relaxed));
    CHECK(blocks_processed.load(std::memory_order_relaxed) > 0);

    // The final swap must still be fully usable.
    CHECK(stage_load_sfz(engine, sfz_a.c_str()) == STAGE_OK);
    CHECK(stage_push_midi(engine, 0, kNoteOn60, 3));
    CHECK(process_blocks(engine, 16, kHotSwapBlockSize) > 1.0e-3f);
    CHECK(stage_push_midi(engine, 0, kNoteOff60, 3));
    process_blocks(engine, 128, kHotSwapBlockSize);

    stage_destroy(engine);
}

} // namespace

int main() {
    test_load_and_render();
    test_transpose_note_off();
    test_key_range();
    test_enable_and_volume();
    test_sustain_pedal();
    test_pitch_wheel();
    test_failed_load_keeps_previous();
    test_hot_swap();

    std::puts("all openstage slot piano tests passed");
    return EXIT_SUCCESS;
}
