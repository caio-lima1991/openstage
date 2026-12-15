// SPDX-License-Identifier: GPL-3.0-or-later

#include "slot_piano.hpp"

#include "openstage/stage_dsp.h"

#include <algorithm>
#include <string>

namespace openstage {

PianoSlot::Instance::Instance(double sample_rate, uint32_t max_block_size) {
    synth.setSampleRate(static_cast<float>(sample_rate));
    synth.setSamplesPerBlock(static_cast<int>(max_block_size));
    synth.setNumVoices(kNumVoices);
}

PianoSlot::PianoSlot() noexcept = default;

PianoSlot::~PianoSlot() {
    // stage_destroy() must not race with stage_process() or load(). At this
    // point no audio thread may be rendering, so every instance can be
    // destroyed directly on the calling thread.
    Instance* current = current_.exchange(nullptr, std::memory_order_seq_cst);
    delete current;
    retired_.clear();
}

int PianoSlot::load(const char* sfz_path, double sample_rate,
                    uint32_t max_block_size) noexcept {
    if (sfz_path == nullptr || sfz_path[0] == '\0' || !(sample_rate > 0.0) ||
        max_block_size == 0) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }

    try {
        std::lock_guard<std::mutex> lock(load_mutex_);

        // Destroy any retired instances whose grace period has elapsed
        // before allocating another one.
        drain_retired_locked();

        auto instance = std::make_unique<Instance>(sample_rate, max_block_size);
        if (!instance->synth.loadSfzFile(std::string(sfz_path))) {
            return STAGE_ERROR_IO;
        }

        // Reserve the retirement slot before publishing so that no
        // allocation can happen after the pointer becomes visible to the
        // audio thread.
        retired_.reserve(retired_.size() + 1);

        Instance* new_instance = instance.release();
        Instance* previous =
            current_.exchange(new_instance, std::memory_order_seq_cst);
        if (previous != nullptr) {
            previous->retire_epoch =
                audio_epoch_.load(std::memory_order_seq_cst);
            retired_.emplace_back(previous);
        }

        return STAGE_OK;
    } catch (...) {
        // Allocation or sfizz failure: leave the previous instrument
        // published and untouched.
        return STAGE_ERROR_IO;
    }
}

void PianoSlot::begin_block(uint32_t num_frames) noexcept {
    block_frames_ = num_frames;

    // The sequentially consistent increment/load pair is the handshake that
    // makes the retirement protocol safe. See the class documentation.
    audio_epoch_.fetch_add(1, std::memory_order_seq_cst);
    Instance* current = current_.load(std::memory_order_seq_cst);
    if (current != audio_instance_) {
        audio_instance_ = current;
        // Notes belong to the instance that received their note-on. A newly
        // published instrument starts with a clean note state.
        clear_active_notes();
    }
}

void PianoSlot::note_on(int delay, uint8_t channel, uint8_t note,
                        uint8_t velocity, int key_low, int key_high,
                        int transpose) noexcept {
    const std::size_t index =
        static_cast<std::size_t>(channel) * kMidiNotes + note;
    ActiveNote& state = active_notes_[index];

    // The key range filters the incoming MIDI note, matching the engine's
    // fallback voice allocation. Transpose is applied afterwards.
    if (note < key_low || note > key_high) {
        // If the key was held before the range changed, release it so a
        // filtered note can never remain sounding.
        if (state.active) {
            audio_instance_->synth.noteOff(delay, state.transposed, 0);
            state.active = false;
        }
        return;
    }

    const int transposed = static_cast<int>(note) + transpose;
    if (transposed < 0 || transposed > 127) {
        if (state.active) {
            audio_instance_->synth.noteOff(delay, state.transposed, 0);
            state.active = false;
        }
        return;
    }

    if (state.active) {
        // Re-triggering the same key: stop the previous note first.
        audio_instance_->synth.noteOff(delay, state.transposed, 0);
    }

    audio_instance_->synth.noteOn(delay, transposed, velocity);
    state.active = true;
    state.transposed = static_cast<uint8_t>(transposed);
}

void PianoSlot::note_off(int delay, uint8_t channel, uint8_t note,
                         uint8_t velocity, int transpose) noexcept {
    const std::size_t index =
        static_cast<std::size_t>(channel) * kMidiNotes + note;
    ActiveNote& state = active_notes_[index];

    if (state.active) {
        // Always release the exact note that was started, even if the
        // transpose or key range changed while the key was held.
        audio_instance_->synth.noteOff(delay, state.transposed, velocity);
        state.active = false;
        return;
    }

    // Best-effort release for notes that were started before this tracker
    // saw them (for example immediately before an instrument swap). A
    // note-off for a non-playing note is harmless.
    const int transposed = static_cast<int>(note) + transpose;
    if (transposed >= 0 && transposed <= 127) {
        audio_instance_->synth.noteOff(delay, transposed, velocity);
    }
}

void PianoSlot::dispatch_midi(uint32_t frame_offset, const uint8_t* data,
                              uint32_t size, int key_low, int key_high,
                              int transpose) noexcept {
    if (audio_instance_ == nullptr || data == nullptr || size < 2 ||
        block_frames_ == 0) {
        return;
    }

    const int delay = static_cast<int>(
        std::min<uint32_t>(frame_offset, block_frames_ - 1));
    const uint8_t status = data[0];
    const uint8_t type = static_cast<uint8_t>(status & 0xF0u);
    const uint8_t channel = static_cast<uint8_t>(status & 0x0Fu);
    const uint8_t data1 = data[1];
    const uint8_t data2 = size >= 3 ? data[2] : 0;

    switch (type) {
    case 0x90u: // note on, velocity 0 is note off
        if (data2 == 0) {
            note_off(delay, channel, data1, 0, transpose);
        } else {
            note_on(delay, channel, data1, data2, key_low, key_high,
                    transpose);
        }
        break;
    case 0x80u: // note off
        note_off(delay, channel, data1, data2, transpose);
        break;
    case 0xB0u: // control change, including CC64 sustain
        if (data1 == 120 || data1 == 123) {
            // sfizz applies the panic with the correct delay internally.
            clear_active_notes();
        }
        audio_instance_->synth.cc(delay, data1, data2);
        break;
    case 0xE0u: { // pitch wheel: 14-bit value centred at 8192
        const int pitch =
            static_cast<int>(data1) | (static_cast<int>(data2) << 7);
        audio_instance_->synth.pitchWheel(delay, pitch - 8192);
        break;
    }
    default:
        break;
    }
}

void PianoSlot::render(float* left, float* right,
                       uint32_t num_frames) noexcept {
    if (audio_instance_ == nullptr || left == nullptr || right == nullptr ||
        num_frames == 0) {
        return;
    }

    float* buffers[2] = {left, right};
    audio_instance_->synth.renderBlock(buffers, num_frames, 1);
}

void PianoSlot::reset() noexcept {
    if (audio_instance_ != nullptr) {
        audio_instance_->synth.allSoundOff();
    }
    clear_active_notes();
}

void PianoSlot::all_notes_off() noexcept { reset(); }

void PianoSlot::drain_retired() noexcept {
    try {
        std::lock_guard<std::mutex> lock(load_mutex_);
        drain_retired_locked();
    } catch (...) {
        // Nothing useful to do from a reaping call.
    }
}

void PianoSlot::clear_active_notes() noexcept {
    active_notes_.fill(ActiveNote{});
}

void PianoSlot::drain_retired_locked() noexcept {
    const uint64_t epoch = audio_epoch_.load(std::memory_order_seq_cst);
    auto it = retired_.begin();
    while (it != retired_.end()) {
        if (epoch > (*it)->retire_epoch) {
            // The audio thread has started a new block since publication,
            // so it can no longer be using this instance.
            it = retired_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace openstage
