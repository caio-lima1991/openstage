// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>

namespace openstage {

/**
 * setBfree-backed tonewheel organ slot.
 *
 * All setBfree objects, look-up tables, delay lines and working buffers are
 * allocated during construction (stage_create()). Audio processing is
 * chunked in the native setBfree block size of 128 samples; events invalidate
 * any pre-rendered residual so a note change takes effect on its exact block
 * frame. No allocation, locking or I/O occurs in any audio-thread method.
 */
class OrganSlot {
public:
    explicit OrganSlot(double sample_rate);
    ~OrganSlot();

    OrganSlot(const OrganSlot&) = delete;
    OrganSlot& operator=(const OrganSlot&) = delete;

    void set_enabled(bool enabled) noexcept;
    bool enabled() const noexcept;

    void set_drawbar(int index, int value) noexcept;
    void set_percussion(bool enabled) noexcept;
    void set_leslie_speed(int speed) noexcept;

    void note_on(uint8_t channel, uint8_t note, uint8_t velocity,
                 int key_low, int key_high, int transpose) noexcept;
    void note_off(uint8_t channel, uint8_t note) noexcept;
    void all_notes_off() noexcept;

    /** Audio thread: render one stereo sample (128-sample internal chunks). */
    void render_sample(float& left, float& right) noexcept;

    /** Audio thread: drop pre-rendered audio so the next event is immediate. */
    void discard_pending() noexcept;

    /** Audio thread: silence voices and clear the effect tails. */
    void reset() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace openstage
