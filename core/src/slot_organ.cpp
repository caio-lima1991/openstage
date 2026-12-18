// SPDX-License-Identifier: GPL-3.0-or-later

#include "slot_organ.hpp"

#include "openstage/stage_dsp.h"
#include "setbfree_shim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <utility>

extern "C" {
#include "global_inst.h"
#include "main.h"
#include "midi.h"
#include "overdrive.h"
#include "reverb.h"
#include "tonegen.h"
#include "vibrato.h"
#include "whirl.h"
}

namespace openstage {

namespace {

constexpr std::size_t kChunkSize = BUFFER_SIZE_SAMPLES;
constexpr int kFirstOrganMidiNote = firstMIDINote; // 36
constexpr int kLastOrganMidiNote = 96;             // 61-key upper manual
constexpr int kOrganKeyCount = kLastOrganMidiNote - kFirstOrganMidiNote + 1;
constexpr float kTailSilenceThreshold = 1.0e-4f;
constexpr uint8_t kNoKey = 255;

std::mutex& setbfree_init_mutex() noexcept {
    static std::mutex mutex;
    return mutex;
}

} // namespace

struct OrganSlot::Impl {
    explicit Impl(double rate) : sample_rate(rate) {
        for (auto& row : active_key) {
            row.fill(kNoKey);
        }
        key_refs.fill(0);
        drawbars = {8u, 8u, 6u, 0u, 0u, 0u, 0u, 0u, 0u};

        midicfg = openstage_setbfree_midicfg_create();
        tonegen = allocTonegen();
        reverb = allocReverb();
        whirl = allocWhirl();
        preamp = allocPreamp();
        if (midicfg == nullptr || tonegen == nullptr || reverb == nullptr ||
            whirl == nullptr || preamp == nullptr) {
            cleanup();
            throw std::bad_alloc();
        }

        instance.synth = tonegen;
        instance.midicfg = midicfg;
        instance.reverb = reverb;
        instance.whirl = whirl;
        instance.preamp = preamp;

        {
            // setBfree keeps a couple of globals during initialisation.
            // Construction runs on the control thread; serialise it so two
            // concurrently created engines cannot race on SampleRateD.
            std::lock_guard<std::mutex> lock(setbfree_init_mutex());
            SampleRateD = sample_rate;
            initToneGenerator(tonegen, midicfg);
            initVibrato(tonegen, midicfg);
            initPreamp(preamp, midicfg);
            initReverb(reverb, midicfg, sample_rate);
            initWhirl(whirl, midicfg, sample_rate);
        }

        setDrawBars(&instance, 0, drawbars.data());
        setPercussionEnabled(tonegen, 0);
    }

    ~Impl() { cleanup(); }

    void cleanup() noexcept {
        if (reverb != nullptr) {
            freeReverb(reverb);
            reverb = nullptr;
        }
        if (whirl != nullptr) {
            freeWhirl(whirl);
            whirl = nullptr;
        }
        if (tonegen != nullptr) {
            freeToneGenerator(tonegen);
            tonegen = nullptr;
        }
        if (preamp != nullptr) {
            freePreamp(preamp);
            preamp = nullptr;
        }
        if (midicfg != nullptr) {
            openstage_setbfree_midicfg_destroy(midicfg);
            midicfg = nullptr;
        }
    }

    void discard_pending() noexcept {
        residual_index = 0;
        residual_count = 0;
    }

    void press_key(int key) noexcept {
        if (key < 0 || key >= kOrganKeyCount) {
            return;
        }
        const std::size_t index = static_cast<std::size_t>(key);
        int& refs = key_refs[index];
        if (refs == 0 && tonegen_down[index]) {
            // Released and pressed again before the tone generator consumed
            // its key-off: preserve the re-attack.
            pending_retrigger[index] = true;
        }
        ++refs;
    }

    void release_key(int key) noexcept {
        if (key < 0 || key >= kOrganKeyCount) {
            return;
        }
        int& refs = key_refs[static_cast<std::size_t>(key)];
        if (refs <= 0) {
            return;
        }
        --refs;
    }

    void sync_tonegen_keys() noexcept {
        // setBfree's message queue holds 1024 entries and is consumed at the
        // start of each 128-sample block, but a single engine block can carry
        // up to 1024 staged MIDI events. Collapse the key state to at most two
        // messages per organ key right before rendering so the queue can
        // never overflow.
        for (int key = 0; key < kOrganKeyCount; ++key) {
            const std::size_t index = static_cast<std::size_t>(key);
            const bool desired = key_refs[index] > 0;
            const bool down = tonegen_down[index];
            if (desired && !down) {
                oscKeyOn(tonegen, static_cast<unsigned char>(key),
                         static_cast<unsigned char>(key));
                tonegen_down[index] = true;
                pending_retrigger[index] = false;
            } else if (!desired && down) {
                oscKeyOff(tonegen, static_cast<unsigned char>(key),
                          static_cast<unsigned char>(key));
                tonegen_down[index] = false;
                pending_retrigger[index] = false;
            } else if (desired && down && pending_retrigger[index]) {
                // oscKeyOn emits an off/on pair when the key is active.
                oscKeyOn(tonegen, static_cast<unsigned char>(key),
                         static_cast<unsigned char>(key));
                pending_retrigger[index] = false;
            }
        }
    }

    void release_entry(uint8_t channel, uint8_t note) noexcept {
        const std::size_t ch = static_cast<std::size_t>(channel) & 15u;
        const std::size_t nt = static_cast<std::size_t>(note) & 127u;
        uint8_t& entry = active_key[ch][nt];
        if (entry == kNoKey) {
            return;
        }
        const int key = entry;
        entry = kNoKey;
        --active_entries;
        release_key(key);
        if (active_entries <= 0) {
            active_entries = 0;
            tail_active = true;
        }
    }

    void all_notes_off() noexcept {
        bool changed = false;
        for (std::size_t ch = 0; ch < active_key.size(); ++ch) {
            for (std::size_t nt = 0; nt < active_key[ch].size(); ++nt) {
                uint8_t& entry = active_key[ch][nt];
                if (entry != kNoKey) {
                    const int key = entry;
                    entry = kNoKey;
                    release_key(key);
                    changed = true;
                }
            }
        }
        active_entries = 0;
        if (changed) {
            tail_active = true;
        }
    }

    void flush_after_release() noexcept {
        // Let tonegen consume pending key-off messages and finish its
        // 128-sample release envelope without running the effect tails.
        sync_tonegen_keys();
        oscGenerateFragment(tonegen, tone_buf.data(), kChunkSize);
        oscGenerateFragment(tonegen, tone_buf.data(), kChunkSize);
    }

    void clear_tonegen_state() noexcept {
        if (tonegen == nullptr) {
            return;
        }
        std::memset(tonegen->swlBuffer, 0, sizeof(tonegen->swlBuffer));
        std::memset(tonegen->vibBuffer, 0, sizeof(tonegen->vibBuffer));
        std::memset(tonegen->vibYBuffr, 0, sizeof(tonegen->vibYBuffr));
        std::memset(tonegen->prcBuffer, 0, sizeof(tonegen->prcBuffer));
        std::memset(tonegen->inst_vibrato.vibBuffer, 0,
                    sizeof(tonegen->inst_vibrato.vibBuffer));
        tonegen->inst_vibrato.stator = 0;
        tonegen->inst_vibrato.outPos = (BUF_SIZE_BYTES - 1) / 2;
        tonegen->msgQueueReader = tonegen->msgQueue;
        tonegen->msgQueueWriter = tonegen->msgQueue;
        tonegen->upperKeyCount = 0;
        tonegen->percEnvGain = tonegen->percEnvGainReset;
        tonegen_down.fill(false);
        pending_retrigger.fill(false);
    }

    void clear_effect_state() noexcept {
        if (reverb != nullptr) {
            for (int i = 0; i < RV_NZ; ++i) {
                if (reverb->delays[i] != nullptr && reverb->endp[i] != nullptr &&
                    reverb->endp[i] > reverb->delays[i]) {
                    const std::size_t count = static_cast<std::size_t>(
                        reverb->endp[i] - reverb->delays[i]);
                    std::memset(reverb->delays[i], 0,
                                count * sizeof(float));
                    reverb->idxp[i] = reverb->idx0[i];
                }
            }
            reverb->yy1 = 0.0f;
            reverb->y_1 = 0.0f;
        }
        if (whirl != nullptr) {
            std::memset(whirl->HLbuf, 0, sizeof(whirl->HLbuf));
            std::memset(whirl->HRbuf, 0, sizeof(whirl->HRbuf));
            std::memset(whirl->DLbuf, 0, sizeof(whirl->DLbuf));
            std::memset(whirl->DRbuf, 0, sizeof(whirl->DRbuf));
            std::memset(whirl->adx0, 0, sizeof(whirl->adx0));
            std::memset(whirl->adx1, 0, sizeof(whirl->adx1));
            std::memset(whirl->adx2, 0, sizeof(whirl->adx2));
            std::memset(whirl->z, 0, sizeof(whirl->z));
            whirl->adi0 = 0;
            whirl->adi1 = 0;
            whirl->adi2 = 0;
            whirl->outpos = 0;
            whirl->hornAngleGRD = 0.0;
            whirl->drumAngleGRD = 0.0;
            // Restore the Leslie filter coefficients captured at
            // construction, but clear the two state cells of each filter.
            std::memcpy(whirl->drfL, saved_drfL.data(), sizeof(whirl->drfL));
            std::memcpy(whirl->drfR, saved_drfR.data(), sizeof(whirl->drfR));
            std::memcpy(whirl->hafw, saved_hafw.data(), sizeof(whirl->hafw));
            std::memcpy(whirl->hbfw, saved_hbfw.data(), sizeof(whirl->hbfw));
            whirl->drfL[z0] = 0.0f;
            whirl->drfL[z1] = 0.0f;
            whirl->drfR[z0] = 0.0f;
            whirl->drfR[z1] = 0.0f;
            whirl->hafw[z0] = 0.0f;
            whirl->hafw[z1] = 0.0f;
            whirl->hbfw[z0] = 0.0f;
            whirl->hbfw[z1] = 0.0f;
        }
    }

    void render_chunk() noexcept {
        sync_tonegen_keys();
        oscGenerateFragment(tonegen, tone_buf.data(), kChunkSize);
        ::preamp(preamp, tone_buf.data(), preamp_buf.data(), kChunkSize);
        ::reverb(reverb, preamp_buf.data(), reverb_buf.data(), kChunkSize);
        whirlProc3(whirl, reverb_buf.data(), out_l.data(), out_r.data(),
                   tmp_l.data(), tmp_r.data(), kChunkSize);
        residual_index = 0;
        residual_count = kChunkSize;

        if (active_entries == 0) {
            float peak = 0.0f;
            for (std::size_t i = 0; i < kChunkSize; ++i) {
                peak = std::max(peak, std::fabs(out_l[i]));
                peak = std::max(peak, std::fabs(out_r[i]));
            }
            tail_active = peak >= kTailSilenceThreshold;
        }
    }

    double sample_rate;
    void* midicfg = nullptr;
    b_tonegen* tonegen = nullptr;
    b_reverb* reverb = nullptr;
    b_whirl* whirl = nullptr;
    void* preamp = nullptr;
    b_instance instance{};

    std::array<float, kChunkSize> tone_buf{};
    std::array<float, kChunkSize> preamp_buf{};
    std::array<float, kChunkSize> reverb_buf{};
    std::array<float, kChunkSize> out_l{};
    std::array<float, kChunkSize> out_r{};
    std::array<float, kChunkSize> tmp_l{};
    std::array<float, kChunkSize> tmp_r{};

    std::size_t residual_index = 0;
    std::size_t residual_count = 0;

    std::array<std::array<uint8_t, 128>, 16> active_key{};
    std::array<int, kOrganKeyCount> key_refs{};
    std::array<bool, kOrganKeyCount> tonegen_down{};
    std::array<bool, kOrganKeyCount> pending_retrigger{};
    int active_entries = 0;
    bool tail_active = false;

    std::array<unsigned int, 9> drawbars{};
    bool enabled = true;

    // Snapshot of whirl filter coefficients so reset() can clear state
    // without disturbing the configured Leslie EQ.
    std::array<iir_t, 8> saved_drfL{};
    std::array<iir_t, 8> saved_drfR{};
    std::array<iir_t, 8> saved_hafw{};
    std::array<iir_t, 8> saved_hbfw{};
    bool filter_snapshot_taken = false;

    void capture_filter_snapshot() noexcept {
        if (filter_snapshot_taken || whirl == nullptr) {
            return;
        }
        std::memcpy(saved_drfL.data(), whirl->drfL, sizeof(whirl->drfL));
        std::memcpy(saved_drfR.data(), whirl->drfR, sizeof(whirl->drfR));
        std::memcpy(saved_hafw.data(), whirl->hafw, sizeof(whirl->hafw));
        std::memcpy(saved_hbfw.data(), whirl->hbfw, sizeof(whirl->hbfw));
        filter_snapshot_taken = true;
    }
};

OrganSlot::OrganSlot(double sample_rate)
    : impl_(std::make_unique<Impl>(sample_rate)) {
    impl_->capture_filter_snapshot();
}

OrganSlot::~OrganSlot() = default;

void OrganSlot::set_enabled(bool enabled) noexcept {
    if (impl_->enabled == enabled) {
        return;
    }
    impl_->enabled = enabled;
    if (!enabled) {
        impl_->all_notes_off();
        impl_->discard_pending();
    } else {
        // Re-enabling must not resurrect a previously bypassed tail. The
        // queued key-off messages (if any) are consumed by the next render
        // chunk, which is only generated when a new key is pressed.
        impl_->discard_pending();
        impl_->tail_active = false;
    }
}

bool OrganSlot::enabled() const noexcept { return impl_->enabled; }

void OrganSlot::set_drawbar(int index, int value) noexcept {
    if (index < 0 || index >= 9) {
        return;
    }
    const int clamped = value < 0 ? 0 : (value > 8 ? 8 : value);
    if (impl_->drawbars[static_cast<std::size_t>(index)] ==
        static_cast<unsigned int>(clamped)) {
        return;
    }
    impl_->drawbars[static_cast<std::size_t>(index)] =
        static_cast<unsigned int>(clamped);
    setDrawBars(&impl_->instance, 0, impl_->drawbars.data());
    impl_->discard_pending();
}

void OrganSlot::set_percussion(bool enabled) noexcept {
    setPercussionEnabled(impl_->tonegen, enabled ? 1 : 0);
    impl_->discard_pending();
}

void OrganSlot::set_leslie_speed(int speed) noexcept {
    int whirl_speed = WHIRL_SLOW;
    switch (speed) {
    case STAGE_LESLIE_SPEED_FAST:
        whirl_speed = WHIRL_FAST;
        break;
    case STAGE_LESLIE_SPEED_STOP:
        whirl_speed = WHIRL_STOP;
        break;
    case STAGE_LESLIE_SPEED_SLOW:
    default:
        whirl_speed = WHIRL_SLOW;
        break;
    }
    setRevSelect(impl_->whirl, whirl_speed);
    impl_->discard_pending();
}

void OrganSlot::note_on(uint8_t channel, uint8_t note, uint8_t velocity,
                        int key_low, int key_high, int transpose) noexcept {
    (void)velocity;
    if (!impl_->enabled) {
        return;
    }

    const std::size_t ch = static_cast<std::size_t>(channel) & 15u;
    const std::size_t nt = static_cast<std::size_t>(note) & 127u;
    const bool had_mapping = impl_->active_key[ch][nt] != kNoKey;
    if (had_mapping) {
        // Re-triggering the same key must take effect on this exact frame.
        impl_->discard_pending();
        impl_->release_entry(channel, note);
    }

    if (static_cast<int>(note) < key_low ||
        static_cast<int>(note) > key_high) {
        return;
    }
    const int transposed = static_cast<int>(note) + transpose;
    if (transposed < kFirstOrganMidiNote ||
        transposed > kLastOrganMidiNote) {
        return;
    }
    impl_->discard_pending();
    impl_->tail_active = false;
    const int key = transposed - kFirstOrganMidiNote;
    impl_->active_key[ch][nt] = static_cast<uint8_t>(key);
    ++impl_->active_entries;
    impl_->press_key(key);
}

void OrganSlot::note_off(uint8_t channel, uint8_t note) noexcept {
    const std::size_t ch = static_cast<std::size_t>(channel) & 15u;
    const std::size_t nt = static_cast<std::size_t>(note) & 127u;
    if (impl_->active_key[ch][nt] != kNoKey) {
        impl_->discard_pending();
        impl_->release_entry(channel, note);
    }
}

void OrganSlot::all_notes_off() noexcept {
    impl_->discard_pending();
    impl_->all_notes_off();
}

void OrganSlot::render_sample(float& left, float& right) noexcept {
    // While disabled the engine keeps rendering only until its gain fade
    // completes; the slot itself stops generating after the release tail.
    if (impl_->residual_count == 0 &&
        (impl_->active_entries == 0 && !impl_->tail_active)) {
        left = 0.0f;
        right = 0.0f;
        return;
    }
    if (impl_->residual_count == 0) {
        impl_->render_chunk();
    }
    left = impl_->out_l[impl_->residual_index];
    right = impl_->out_r[impl_->residual_index];
    ++impl_->residual_index;
    --impl_->residual_count;
}

void OrganSlot::discard_pending() noexcept { impl_->discard_pending(); }

void OrganSlot::reset() noexcept {
    impl_->discard_pending();
    impl_->all_notes_off();
    impl_->flush_after_release();
    impl_->clear_tonegen_state();
    impl_->clear_effect_state();
    impl_->discard_pending();
    impl_->tail_active = false;
    // Refill the residual with a silent chunk from the clean state if the
    // organ is enabled; this keeps the next block deterministic.
    impl_->residual_index = 0;
    impl_->residual_count = 0;
}

} // namespace openstage
