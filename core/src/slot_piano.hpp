// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sfizz.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace openstage {

/**
 * SFZ-backed piano slot.
 *
 * Publication protocol
 * --------------------
 * The worker/control thread creates and configures a complete sfz::Sfizz
 * instance, then swaps it into `current_` with a sequentially consistent
 * atomic exchange. The audio thread reads `current_` once per block and
 * renders that instance for the whole block.
 *
 * The old instance is appended to `retired_` together with the audio epoch
 * observed after publication. It is destroyed only by the worker thread,
 * once the audio thread has advanced past that epoch. This guarantees that
 * the audio thread is no longer inside a block which could still hold the
 * old instance. No sfz::Sfizz object is ever destroyed in stage_process().
 *
 * Threading
 * ---------
 * - load()/~PianoSlot()/drain_retired(): worker/control thread only.
 * - begin_block()/dispatch_midi()/render()/reset(): audio thread only.
 * - Only one worker thread may call load() at a time. The internal mutex is
 *   never touched by the audio thread.
 *
 * Upstream note: constructing an sfz::Sfizz touches sfizz's process-global
 * SIMD dispatcher table, and its FilePool teardown touches a non-atomic
 * `garbageFlag`. Instrumented ThreadSanitizer runs report those two races
 * inside sfizz when a new instance is built or torn down; no data race was
 * observed in this class's publication/retirement protocol.
 */
class PianoSlot {
public:
    static constexpr int kNumVoices = 64;
    static constexpr std::size_t kMidiChannels = 16;
    static constexpr std::size_t kMidiNotes = 128;

    PianoSlot() noexcept;
    ~PianoSlot();

    PianoSlot(const PianoSlot&) = delete;
    PianoSlot& operator=(const PianoSlot&) = delete;

    /**
     * Worker/control thread only.
     *
     * Builds and loads a new sfz::Sfizz instance and publishes it to the
     * audio thread. Never call this from the audio callback.
     */
    int load(const char* sfz_path, double sample_rate,
             uint32_t max_block_size) noexcept;

    /** Audio thread: start a new block and publish the current instance. */
    void begin_block(uint32_t num_frames) noexcept;

    /** Audio thread: true when an SFZ instrument is published. */
    bool has_instrument() const noexcept { return audio_instance_ != nullptr; }

    /**
     * Audio thread: forward one MIDI channel message.
     *
     * `frame_offset` is relative to the current block and is passed to
     * sfizz as the event delay. key_low/key_high/transpose are the current
     * slot parameters. Note-off always uses the note that was actually
     * started at note-on, so changing transpose while a key is held cannot
     * leave a stuck note behind.
     */
    void dispatch_midi(uint32_t frame_offset, const uint8_t* data,
                       uint32_t size, int key_low, int key_high,
                       int transpose) noexcept;

    /** Audio thread: render one stereo block into preallocated buffers. */
    void render(float* left, float* right, uint32_t num_frames) noexcept;

    /** Audio thread: silence all voices and clear note tracking. */
    void reset() noexcept;

    /** Audio thread: panic; stops every voice. */
    void all_notes_off() noexcept;

    /** Worker/control thread: destroy instances whose audio epoch passed. */
    void drain_retired() noexcept;

private:
    struct Instance {
        Instance(double sample_rate, uint32_t max_block_size);
        sfz::Sfizz synth;
        uint64_t retire_epoch{0};
    };

    static_assert(std::atomic<Instance*>::is_always_lock_free,
                  "PianoSlot requires lock-free pointer atomics");
    static_assert(std::atomic<uint64_t>::is_always_lock_free,
                  "PianoSlot requires lock-free 64-bit atomics");

    struct ActiveNote {
        bool active{false};
        uint8_t transposed{0};
    };

    void clear_active_notes() noexcept;
    void drain_retired_locked() noexcept;
    void note_on(int delay, uint8_t channel, uint8_t note, uint8_t velocity,
                 int key_low, int key_high, int transpose) noexcept;
    void note_off(int delay, uint8_t channel, uint8_t note,
                  uint8_t velocity, int transpose) noexcept;

    // Worker/control side.
    std::mutex load_mutex_;
    std::atomic<Instance*> current_{nullptr};
    std::vector<std::unique_ptr<Instance>> retired_;

    // Audio side.
    std::atomic<uint64_t> audio_epoch_{0};
    Instance* audio_instance_{nullptr};
    uint32_t block_frames_{0};
    std::array<ActiveNote, kMidiChannels * kMidiNotes> active_notes_{};
};

} // namespace openstage
