// SPDX-License-Identifier: GPL-3.0-or-later

#include "openstage/stage_dsp.h"

#include "param_smoother.hpp"
#include "spsc_ring_buffer.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <thread>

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

void test_create_destroy() {
    CHECK(stage_create(0.0, kBlockSize) == nullptr);
    CHECK(stage_create(-48000.0, kBlockSize) == nullptr);
    CHECK(stage_create(kSampleRate, 0) == nullptr);

    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    stage_reset(engine);
    stage_destroy(engine);
    stage_destroy(nullptr);
    stage_reset(nullptr);

    std::array<float, kBlockSize> left{};
    std::array<float, kBlockSize> right{};
    stage_process(nullptr, left.data(), right.data(), kBlockSize);
}

void test_initial_silence() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    std::array<float, kBlockSize> left{};
    std::array<float, kBlockSize> right{};
    stage_process(engine, left.data(), right.data(), kBlockSize);

    for (std::size_t index = 0; index < kBlockSize; ++index) {
        CHECK(left[index] == 0.0f);
        CHECK(right[index] == 0.0f);
    }

    stage_destroy(engine);
}

void test_argument_validation() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    const uint8_t note_on[3] = {0x90, 60, 100};
    CHECK(!stage_push_midi(nullptr, 0, note_on, 3));
    CHECK(!stage_push_midi(engine, 0, nullptr, 3));
    CHECK(!stage_push_midi(engine, 0, note_on, 0));
    CHECK(!stage_push_midi(engine, 0, note_on, 4));

    CHECK(!stage_set_param(nullptr, STAGE_PARAM_MASTER_GAIN, 1.0f));
    CHECK(!stage_set_param(engine, 9999, 1.0f));
    CHECK(!stage_set_param(engine, STAGE_PARAM_MASTER_GAIN,
                           std::numeric_limits<float>::quiet_NaN()));

    CHECK(stage_load_sfz(nullptr, "x.sfz") == STAGE_ERROR_INVALID_ARGUMENT);
    CHECK(stage_load_sfz(engine, nullptr) == STAGE_ERROR_INVALID_ARGUMENT);
    CHECK(stage_load_sfz(engine, "") == STAGE_ERROR_INVALID_ARGUMENT);
    CHECK(stage_load_sfz(engine, "/__openstage_missing__/x.sfz") ==
          STAGE_ERROR_IO);

    stage_destroy(engine);
}

void test_spsc_ring_buffer() {
    openstage::SpscRingBuffer<int, 8> queue;
    CHECK(queue.capacity() == 7);
    CHECK(queue.empty());

    for (int value = 0; value < 7; ++value) {
        CHECK(queue.try_push(value));
    }
    CHECK(!queue.try_push(42));
    CHECK(queue.size_approx() == 7);

    for (int expected = 0; expected < 7; ++expected) {
        int value = -1;
        CHECK(queue.try_pop(value));
        CHECK(value == expected);
    }
    int empty_value = -1;
    CHECK(!queue.try_pop(empty_value));
    CHECK(queue.empty());

    constexpr int kItems = 100000;
    std::atomic<bool> consumer_error{false};

    std::thread producer([&queue, &consumer_error] {
        for (int value = 0; value < kItems; ++value) {
            while (!queue.try_push(value)) {
                if (consumer_error.load(std::memory_order_relaxed)) {
                    return;
                }
                std::this_thread::yield();
            }
        }
    });

    std::thread consumer([&queue, &consumer_error] {
        int expected = 0;
        while (expected < kItems) {
            int value = -1;
            if (queue.try_pop(value)) {
                if (value != expected) {
                    consumer_error.store(true, std::memory_order_relaxed);
                    return;
                }
                ++expected;
            } else {
                std::this_thread::yield();
            }
        }
    });

    producer.join();
    consumer.join();

    CHECK(!consumer_error.load());
    CHECK(queue.empty());
}

void test_param_smoother() {
    openstage::ParamSmoother smoother(0.0f, kSampleRate, 5.0);
    smoother.set_target(1.0f);

    float previous = 0.0f;
    for (int index = 0; index < 2000; ++index) {
        const float value = smoother.next();
        CHECK(std::isfinite(value));
        CHECK(value >= previous - 1.0e-6f);
        CHECK(value <= 1.0f + 1.0e-6f);
        previous = value;
    }
    CHECK(std::fabs(previous - 1.0f) < 1.0e-3f);

    smoother.reset(0.5f);
    CHECK(smoother.current() == 0.5f);
    CHECK(!smoother.is_smoothing());

    openstage::ParamSmoother zero_time(0.0f, kSampleRate, 0.0);
    zero_time.set_target(1.0f);
    CHECK(zero_time.next() == 1.0f);
}

void test_concurrent_engine() {
    StageEngine* engine = stage_create(kSampleRate, kBlockSize);
    CHECK(engine != nullptr);

    CHECK(stage_set_param(engine, STAGE_PARAM_MASTER_GAIN, 0.8f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_VOLUME_PIANO, 0.7f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_VOLUME_ORGAN, 0.6f));
    CHECK(stage_set_param(engine, STAGE_PARAM_SLOT_VOLUME_SYNTH, 0.5f));
    CHECK(stage_set_param(engine, STAGE_PARAM_FX_DRIVE, 0.2f));
    CHECK(stage_set_param(engine, STAGE_PARAM_FX_DELAY_MIX, 0.2f));
    CHECK(stage_set_param(engine, STAGE_PARAM_FX_REVERB_MIX, 0.2f));
    CHECK(stage_set_param(engine, STAGE_PARAM_FX_CHORUS_MIX, 0.1f));

    const uint8_t initial_note[3] = {0x90, 60, 100};
    CHECK(stage_push_midi(engine, 0, initial_note, 3));

    std::atomic<bool> stop{false};
    std::atomic<bool> audio_ready{false};
    std::atomic<bool> audio_done{false};
    std::atomic<bool> finite{true};
    std::atomic<bool> in_range{true};
    std::atomic<float> max_abs{0.0f};
    std::atomic<std::uint64_t> midi_attempts{0};
    std::atomic<std::uint64_t> midi_sent{0};
    std::atomic<std::uint64_t> param_attempts{0};
    std::atomic<std::uint64_t> param_sent{0};
    std::atomic<std::uint64_t> blocks_processed{0};

    constexpr int kAudioBlocks = 1000;

    std::thread audio_thread([&] {
        std::array<float, kBlockSize> left{};
        std::array<float, kBlockSize> right{};
        audio_ready.store(true, std::memory_order_release);
        for (int block = 0; block < kAudioBlocks; ++block) {
            stage_process(engine, left.data(), right.data(), kBlockSize);
            for (std::size_t index = 0; index < kBlockSize; ++index) {
                if (!std::isfinite(left[index]) ||
                    !std::isfinite(right[index])) {
                    finite.store(false, std::memory_order_relaxed);
                }
                const float magnitude =
                    std::max(std::fabs(left[index]), std::fabs(right[index]));
                if (magnitude > max_abs.load(std::memory_order_relaxed)) {
                    max_abs.store(magnitude, std::memory_order_relaxed);
                }
                if (magnitude > 1.0f + 1.0e-4f) {
                    in_range.store(false, std::memory_order_relaxed);
                }
            }
            blocks_processed.fetch_add(1, std::memory_order_relaxed);
        }
        audio_done.store(true, std::memory_order_release);
    });

    while (!audio_ready.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    std::thread midi_thread([&] {
        std::uint32_t frame_offset = 0;
        for (int index = 0; index < 6000; ++index) {
            if (stop.load(std::memory_order_acquire)) {
                return;
            }
            const auto note = static_cast<uint8_t>(48 + (index % 25));
            const bool note_on = (index % 3) != 0;
            const uint8_t message[3] = {
                static_cast<uint8_t>(note_on ? 0x90 : 0x80), note,
                static_cast<uint8_t>(note_on ? 100 : 0)};
            midi_attempts.fetch_add(1, std::memory_order_relaxed);
            if (stage_push_midi(engine, frame_offset, message, 3)) {
                midi_sent.fetch_add(1, std::memory_order_relaxed);
            }
            frame_offset = (frame_offset + 37) % kBlockSize;
            if ((index % 8) == 0) {
                std::this_thread::yield();
            }
        }
    });

    std::thread param_thread([&] {
        const std::array<uint32_t, 12> ids = {
            STAGE_PARAM_MASTER_GAIN,
            STAGE_PARAM_SLOT_VOLUME_PIANO,
            STAGE_PARAM_SLOT_VOLUME_ORGAN,
            STAGE_PARAM_SLOT_VOLUME_SYNTH,
            STAGE_PARAM_SLOT_ENABLE_PIANO,
            STAGE_PARAM_SLOT_ENABLE_ORGAN,
            STAGE_PARAM_SLOT_ENABLE_SYNTH,
            STAGE_PARAM_SLOT_KEY_LOW_PIANO,
            STAGE_PARAM_SLOT_KEY_HIGH_SYNTH,
            STAGE_PARAM_SLOT_TRANSPOSE_ORGAN,
            STAGE_PARAM_FX_DRIVE,
            STAGE_PARAM_FX_DELAY_MIX};

        for (int index = 0; index < 6000; ++index) {
            if (stop.load(std::memory_order_acquire)) {
                return;
            }
            const uint32_t id = ids[static_cast<std::size_t>(index) % ids.size()];
            float value = 0.0f;
            switch (id) {
            case STAGE_PARAM_MASTER_GAIN:
                value = 0.3f + static_cast<float>(index % 7) * 0.1f;
                break;
            case STAGE_PARAM_SLOT_ENABLE_PIANO:
            case STAGE_PARAM_SLOT_ENABLE_ORGAN:
            case STAGE_PARAM_SLOT_ENABLE_SYNTH:
                value = (index % 2 == 0) ? 1.0f : 0.0f;
                break;
            case STAGE_PARAM_SLOT_KEY_LOW_PIANO:
                value = static_cast<float>(index % 48);
                break;
            case STAGE_PARAM_SLOT_KEY_HIGH_SYNTH:
                value = static_cast<float>(48 + (index % 60));
                break;
            case STAGE_PARAM_SLOT_TRANSPOSE_ORGAN:
                value = static_cast<float>((index % 9) - 4);
                break;
            case STAGE_PARAM_FX_DRIVE:
            case STAGE_PARAM_FX_DELAY_MIX:
                value = static_cast<float>(index % 5) * 0.2f;
                break;
            default:
                value = 0.2f + static_cast<float>(index % 5) * 0.15f;
                break;
            }
            if (stage_set_param(engine, id, value)) {
                param_sent.fetch_add(1, std::memory_order_relaxed);
            }
            param_attempts.fetch_add(1, std::memory_order_relaxed);
            if ((index % 8) == 0) {
                std::this_thread::yield();
            }
        }
    });

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!audio_done.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }

    stop.store(true, std::memory_order_release);
    audio_thread.join();
    midi_thread.join();
    param_thread.join();

    CHECK(finite.load(std::memory_order_relaxed));
    CHECK(in_range.load(std::memory_order_relaxed));
    CHECK(max_abs.load(std::memory_order_relaxed) > 0.0f);
    CHECK(midi_attempts.load(std::memory_order_relaxed) > 0);
    CHECK(param_attempts.load(std::memory_order_relaxed) > 0);
    CHECK(midi_sent.load(std::memory_order_relaxed) > 0);
    CHECK(param_sent.load(std::memory_order_relaxed) > 0);
    CHECK(blocks_processed.load(std::memory_order_relaxed) ==
          static_cast<std::uint64_t>(kAudioBlocks));

    stage_destroy(engine);
}

} // namespace

int main() {
    test_create_destroy();
    test_initial_silence();
    test_argument_validation();
    test_spsc_ring_buffer();
    test_param_smoother();
    test_concurrent_engine();

    std::puts("all openstage real-time tests passed");
    return EXIT_SUCCESS;
}
