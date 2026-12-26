// SPDX-License-Identifier: GPL-3.0-or-later

#include "openstage/stage_dsp.h"

#include "fx_rack.hpp"
#include "param_smoother.hpp"
#include "slot_organ.hpp"
#include "slot_piano.hpp"
#include "slot_synth.hpp"
#include "spsc_ring_buffer.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>

namespace {

constexpr std::size_t kMidiQueueCapacity = 1024;   // power of two
constexpr std::size_t kParamQueueCapacity = 512;   // power of two
constexpr std::size_t kMaxVoicesPerSlot = 16;
constexpr std::size_t kSlotCount = static_cast<std::size_t>(STAGE_SLOT_COUNT);
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kMaxGain = 4.0f;
constexpr float kSilenceThreshold = 1.0e-4f;
constexpr int kMinTranspose = -24;
constexpr int kMaxTranspose = 24;
constexpr double kEnvelopeAttackMs = 4.0;
constexpr double kEnvelopeReleaseMs = 90.0;
constexpr double kParamSmoothingMs = 8.0;

constexpr uint32_t kMasterGainId = static_cast<uint32_t>(STAGE_PARAM_MASTER_GAIN);
constexpr uint32_t kMasterMuteId = static_cast<uint32_t>(STAGE_PARAM_MASTER_MUTE);
constexpr uint32_t kSlotVolumeBase =
    static_cast<uint32_t>(STAGE_PARAM_SLOT_VOLUME_BASE);
constexpr uint32_t kSlotEnableBase =
    static_cast<uint32_t>(STAGE_PARAM_SLOT_ENABLE_BASE);
constexpr uint32_t kSlotKeyLowBase =
    static_cast<uint32_t>(STAGE_PARAM_SLOT_KEY_LOW_BASE);
constexpr uint32_t kSlotKeyHighBase =
    static_cast<uint32_t>(STAGE_PARAM_SLOT_KEY_HIGH_BASE);
constexpr uint32_t kSlotTransposeBase =
    static_cast<uint32_t>(STAGE_PARAM_SLOT_TRANSPOSE_BASE);
constexpr uint32_t kSlotCountU32 = static_cast<uint32_t>(STAGE_SLOT_COUNT);
constexpr uint32_t kFxDriveId = static_cast<uint32_t>(STAGE_PARAM_FX_DRIVE);
constexpr uint32_t kFxDelayMixId =
    static_cast<uint32_t>(STAGE_PARAM_FX_DELAY_MIX);
constexpr uint32_t kFxReverbMixId =
    static_cast<uint32_t>(STAGE_PARAM_FX_REVERB_MIX);
constexpr uint32_t kFxChorusMixId =
    static_cast<uint32_t>(STAGE_PARAM_FX_CHORUS_MIX);
constexpr uint32_t kFxEqEnableId =
    static_cast<uint32_t>(STAGE_PARAM_FX_EQ_ENABLE);
constexpr uint32_t kFxEqLowDbId =
    static_cast<uint32_t>(STAGE_PARAM_FX_EQ_LOW_DB);
constexpr uint32_t kFxEqMidDbId =
    static_cast<uint32_t>(STAGE_PARAM_FX_EQ_MID_DB);
constexpr uint32_t kFxEqHighDbId =
    static_cast<uint32_t>(STAGE_PARAM_FX_EQ_HIGH_DB);
constexpr uint32_t kFxDriveEnableId =
    static_cast<uint32_t>(STAGE_PARAM_FX_DRIVE_ENABLE);
constexpr uint32_t kFxDriveMixId =
    static_cast<uint32_t>(STAGE_PARAM_FX_DRIVE_MIX);
constexpr uint32_t kFxModEnableId =
    static_cast<uint32_t>(STAGE_PARAM_FX_MOD_ENABLE);
constexpr uint32_t kFxModTypeId =
    static_cast<uint32_t>(STAGE_PARAM_FX_MOD_TYPE);
constexpr uint32_t kFxModRateId =
    static_cast<uint32_t>(STAGE_PARAM_FX_MOD_RATE_HZ);
constexpr uint32_t kFxModDepthId =
    static_cast<uint32_t>(STAGE_PARAM_FX_MOD_DEPTH);
constexpr uint32_t kFxDelayEnableId =
    static_cast<uint32_t>(STAGE_PARAM_FX_DELAY_ENABLE);
constexpr uint32_t kFxDelayTimeId =
    static_cast<uint32_t>(STAGE_PARAM_FX_DELAY_TIME_MS);
constexpr uint32_t kFxDelayFeedbackId =
    static_cast<uint32_t>(STAGE_PARAM_FX_DELAY_FEEDBACK);
constexpr uint32_t kFxReverbEnableId =
    static_cast<uint32_t>(STAGE_PARAM_FX_REVERB_ENABLE);
constexpr uint32_t kFxReverbRoomId =
    static_cast<uint32_t>(STAGE_PARAM_FX_REVERB_ROOM_SIZE);
constexpr uint32_t kFxReverbDecayId =
    static_cast<uint32_t>(STAGE_PARAM_FX_REVERB_DECAY);
constexpr uint32_t kFxEnableId = static_cast<uint32_t>(STAGE_PARAM_FX_ENABLE);

constexpr uint32_t kOrganEnableId =
    static_cast<uint32_t>(STAGE_PARAM_ORGAN_ENABLE);
constexpr uint32_t kOrganVolumeDbId =
    static_cast<uint32_t>(STAGE_PARAM_ORGAN_VOLUME_DB);
constexpr uint32_t kOrganTransposeId =
    static_cast<uint32_t>(STAGE_PARAM_ORGAN_TRANSPOSE);
constexpr uint32_t kOrganKeyLowId =
    static_cast<uint32_t>(STAGE_PARAM_ORGAN_KEY_LOW);
constexpr uint32_t kOrganKeyHighId =
    static_cast<uint32_t>(STAGE_PARAM_ORGAN_KEY_HIGH);
constexpr uint32_t kOrganDrawbarBase =
    static_cast<uint32_t>(STAGE_PARAM_ORGAN_DRAWBAR_BASE);
constexpr uint32_t kOrganDrawbarEnd =
    static_cast<uint32_t>(STAGE_PARAM_ORGAN_DRAWBAR_0) + 9u;
constexpr uint32_t kOrganPercussionId =
    static_cast<uint32_t>(STAGE_PARAM_ORGAN_PERCUSSION);
constexpr uint32_t kOrganLeslieSpeedId =
    static_cast<uint32_t>(STAGE_PARAM_ORGAN_LESLIE_SPEED);

constexpr uint32_t kSynthEnableId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_ENABLE);
constexpr uint32_t kSynthVolumeDbId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_VOLUME_DB);
constexpr uint32_t kSynthTransposeId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_TRANSPOSE);
constexpr uint32_t kSynthKeyLowId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_KEY_LOW);
constexpr uint32_t kSynthKeyHighId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_KEY_HIGH);
constexpr uint32_t kSynthWaveformId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_WAVEFORM);
constexpr uint32_t kSynthCutoffHzId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_CUTOFF_HZ);
constexpr uint32_t kSynthResonanceId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_RESONANCE);
constexpr uint32_t kSynthAttackMsId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_ATTACK_MS);
constexpr uint32_t kSynthReleaseMsId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_RELEASE_MS);
constexpr uint32_t kSynthOsc2WaveformId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_OSC2_WAVEFORM);
constexpr uint32_t kSynthOsc2MixId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_OSC2_MIX);
constexpr uint32_t kSynthOsc2SemitonesId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_OSC2_SEMITONES);
constexpr uint32_t kSynthUnisonVoicesId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_UNISON_VOICES);
constexpr uint32_t kSynthUnisonDetuneId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_UNISON_DETUNE);
constexpr uint32_t kSynthFilterEnvAmountId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_FILTER_ENV_AMOUNT);
constexpr uint32_t kSynthFilterEnvAttackMsId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_FILTER_ENV_ATTACK_MS);
constexpr uint32_t kSynthFilterEnvDecayMsId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_FILTER_ENV_DECAY_MS);
constexpr uint32_t kSynthFilterEnvSustainId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_FILTER_ENV_SUSTAIN);
constexpr uint32_t kSynthFilterEnvReleaseMsId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_FILTER_ENV_RELEASE_MS);
constexpr uint32_t kSynthDriveId = static_cast<uint32_t>(STAGE_PARAM_SYNTH_DRIVE);
constexpr uint32_t kSynthVelocitySensId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_VELOCITY_SENS);
constexpr uint32_t kSynthLfoRateHzId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_LFO_RATE_HZ);
constexpr uint32_t kSynthLfoPitchSemitonesId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_LFO_PITCH_SEMITONES);
constexpr uint32_t kSynthLfoCutoffDepthId =
    static_cast<uint32_t>(STAGE_PARAM_SYNTH_LFO_CUTOFF_DEPTH);

struct MidiEvent {
    uint32_t frame_offset{0};
    uint8_t size{0};
    std::array<uint8_t, 3> data{};
};

struct ParamEvent {
    uint32_t param_id{0};
    float value{0.0f};
};

enum class Waveform {
    Piano,
    Organ,
    Synth
};

float clampf(float value, float lo, float hi) noexcept {
    return std::min(std::max(value, lo), hi);
}

float soft_clip(float x) noexcept {
    if (!std::isfinite(x)) {
        return 0.0f;
    }
    return x / (1.0f + std::fabs(x));
}

bool in_slot_range(uint32_t id, uint32_t base) noexcept {
    return id >= base && id < base + kSlotCountU32;
}

bool is_known_param(uint32_t id) noexcept {
    if (id == kMasterGainId || id == kMasterMuteId) {
        return true;
    }
    if (in_slot_range(id, kSlotVolumeBase) ||
        in_slot_range(id, kSlotEnableBase) ||
        in_slot_range(id, kSlotKeyLowBase) ||
        in_slot_range(id, kSlotKeyHighBase) ||
        in_slot_range(id, kSlotTransposeBase)) {
        return true;
    }
    if (id >= kOrganEnableId && id <= kOrganLeslieSpeedId) {
        return true;
    }
    if (id >= kSynthEnableId && id <= kSynthLfoCutoffDepthId) {
        return true;
    }
    return id >= kFxDriveId && id <= kFxEnableId;
}

struct Voice {
    bool active{false};
    uint8_t note{0};
    uint8_t channel{0};
    float phase{0.0f};
    float phase_increment{0.0f};
    openstage::ParamSmoother envelope{};
    uint64_t age{0};
};

struct Slot {
    std::array<Voice, kMaxVoicesPerSlot> voices{};
    openstage::ParamSmoother gain{};
    Waveform waveform{Waveform::Piano};
    float volume{0.7f};
    bool enabled{true};
    uint8_t key_low{0};
    uint8_t key_high{127};
    int transpose{0};
    uint64_t age_counter{0};
};

} // namespace

struct StageEngine {
    StageEngine(double sample_rate, uint32_t max_block_size);
    ~StageEngine() = default;

    StageEngine(const StageEngine&) = delete;
    StageEngine& operator=(const StageEngine&) = delete;

    void apply_param(uint32_t param_id, float value) noexcept;
    void apply_midi(const MidiEvent& event, bool skip_piano) noexcept;
    void note_on(uint8_t channel, uint8_t note, uint8_t velocity,
                 bool skip_piano) noexcept;
    void note_off(uint8_t channel, uint8_t note, bool skip_piano) noexcept;
    void all_notes_off(bool skip_piano) noexcept;
    void update_slot_gain(std::size_t slot) noexcept;
    void update_master_gain() noexcept;
    void set_slot_enabled(std::size_t slot, bool enabled) noexcept;
    void reset_dsp_state() noexcept;
    int load_sfz(const char* sfz_path) noexcept;
    void render_sample(float& left, float& right, float piano_left,
                       float piano_right) noexcept;

    double sample_rate_;
    uint32_t max_block_size_;

    openstage::OrganSlot organ_slot_;
    openstage::SynthSlot synth_slot_;
    openstage::FxRack fx_rack_;
    bool organ_bypassed_{false};

    std::array<Slot, kSlotCount> slots_{};
    openstage::ParamSmoother master_gain_{};
    float master_gain_value_{1.0f};
    bool master_muted_{false};
    float attack_coefficient_{1.0f};
    float release_coefficient_{1.0f};

    openstage::SpscRingBuffer<MidiEvent, kMidiQueueCapacity> midi_queue_{};
    openstage::SpscRingBuffer<ParamEvent, kParamQueueCapacity> param_queue_{};
    std::array<MidiEvent, kMidiQueueCapacity> midi_staging_{};
    std::size_t midi_staging_count_{0};

    openstage::PianoSlot piano_slot_{};
    std::unique_ptr<float[]> piano_left_{};
    std::unique_ptr<float[]> piano_right_{};
    std::unique_ptr<float[]> mix_left_{};
    std::unique_ptr<float[]> mix_right_{};
    bool piano_sfz_active_{false};

    std::atomic<bool> reset_requested_{false};
};

StageEngine::StageEngine(double sample_rate, uint32_t max_block_size)
    : sample_rate_(sample_rate),
      max_block_size_(max_block_size),
      organ_slot_(sample_rate),
      synth_slot_(sample_rate),
      fx_rack_(sample_rate, max_block_size) {
    attack_coefficient_ =
        openstage::ParamSmoother::coefficient_for(sample_rate_, kEnvelopeAttackMs);
    release_coefficient_ = openstage::ParamSmoother::coefficient_for(
        sample_rate_, kEnvelopeReleaseMs);

    master_gain_.configure(sample_rate_, kParamSmoothingMs);
    master_gain_.reset(master_gain_value_);

    slots_[0].waveform = Waveform::Piano;
    slots_[1].waveform = Waveform::Organ;
    slots_[2].waveform = Waveform::Synth;
    for (auto& slot : slots_) {
        slot.gain.configure(sample_rate_, kParamSmoothingMs);
        slot.gain.reset(slot.enabled ? slot.volume : 0.0f);
    }

    piano_left_ = std::make_unique<float[]>(max_block_size_);
    piano_right_ = std::make_unique<float[]>(max_block_size_);
    mix_left_ = std::make_unique<float[]>(max_block_size_);
    mix_right_ = std::make_unique<float[]>(max_block_size_);
    std::fill_n(piano_left_.get(), max_block_size_, 0.0f);
    std::fill_n(piano_right_.get(), max_block_size_, 0.0f);
    std::fill_n(mix_left_.get(), max_block_size_, 0.0f);
    std::fill_n(mix_right_.get(), max_block_size_, 0.0f);
}

void StageEngine::update_master_gain() noexcept {
    master_gain_.set_target(master_muted_ ? 0.0f : master_gain_value_);
}

void StageEngine::update_slot_gain(std::size_t slot) noexcept {
    Slot& target = slots_[slot];
    target.gain.set_target(target.enabled ? target.volume : 0.0f);
}

void StageEngine::set_slot_enabled(std::size_t slot_index,
                                   bool enabled) noexcept {
    Slot& slot = slots_[slot_index];
    if (slot.enabled == enabled) {
        return;
    }
    slot.enabled = enabled;
    update_slot_gain(slot_index);
    if (slot_index == 1) {
        organ_slot_.set_enabled(enabled);
        organ_bypassed_ = false;
    } else if (slot_index == 2) {
        synth_slot_.set_enabled(enabled);
    }
}

void StageEngine::apply_param(uint32_t param_id, float value) noexcept {
    if (!std::isfinite(value)) {
        return;
    }

    if (param_id == kMasterGainId) {
        master_gain_value_ = clampf(value, 0.0f, kMaxGain);
        update_master_gain();
        return;
    }
    if (param_id == kMasterMuteId) {
        master_muted_ = value >= 0.5f;
        update_master_gain();
        return;
    }
    if (in_slot_range(param_id, kSlotVolumeBase)) {
        const auto slot = static_cast<std::size_t>(param_id - kSlotVolumeBase);
        slots_[slot].volume = clampf(value, 0.0f, kMaxGain);
        update_slot_gain(slot);
        return;
    }
    if (in_slot_range(param_id, kSlotEnableBase)) {
        const auto slot = static_cast<std::size_t>(param_id - kSlotEnableBase);
        set_slot_enabled(slot, value >= 0.5f);
        return;
    }
    if (in_slot_range(param_id, kSlotKeyLowBase)) {
        const auto slot = static_cast<std::size_t>(param_id - kSlotKeyLowBase);
        const int key = std::clamp(static_cast<int>(std::lround(value)), 0, 127);
        slots_[slot].key_low = static_cast<uint8_t>(key);
        if (slots_[slot].key_low > slots_[slot].key_high) {
            slots_[slot].key_high = slots_[slot].key_low;
        }
        return;
    }
    if (in_slot_range(param_id, kSlotKeyHighBase)) {
        const auto slot = static_cast<std::size_t>(param_id - kSlotKeyHighBase);
        const int key = std::clamp(static_cast<int>(std::lround(value)), 0, 127);
        slots_[slot].key_high = static_cast<uint8_t>(key);
        if (slots_[slot].key_high < slots_[slot].key_low) {
            slots_[slot].key_low = slots_[slot].key_high;
        }
        return;
    }
    if (in_slot_range(param_id, kSlotTransposeBase)) {
        const auto slot = static_cast<std::size_t>(param_id - kSlotTransposeBase);
        slots_[slot].transpose =
            std::clamp(static_cast<int>(std::lround(value)), kMinTranspose,
                       kMaxTranspose);
        return;
    }
    if (param_id == kFxEnableId) {
        fx_rack_.set_enabled(value >= 0.5f);
        return;
    }
    if (param_id == kFxEqEnableId) {
        fx_rack_.set_eq_enabled(value >= 0.5f);
        return;
    }
    if (param_id == kFxEqLowDbId) {
        fx_rack_.set_eq_low_db(value);
        return;
    }
    if (param_id == kFxEqMidDbId) {
        fx_rack_.set_eq_mid_db(value);
        return;
    }
    if (param_id == kFxEqHighDbId) {
        fx_rack_.set_eq_high_db(value);
        return;
    }
    if (param_id == kFxDriveEnableId) {
        fx_rack_.set_drive_enabled(value >= 0.5f);
        return;
    }
    if (param_id == kFxDriveId) {
        fx_rack_.set_drive(value);
        return;
    }
    if (param_id == kFxDriveMixId) {
        fx_rack_.set_drive_mix(value);
        return;
    }
    if (param_id == kFxModEnableId) {
        fx_rack_.set_mod_enabled(value >= 0.5f);
        return;
    }
    if (param_id == kFxModTypeId) {
        fx_rack_.set_mod_type(static_cast<int>(std::lround(value)));
        return;
    }
    if (param_id == kFxModRateId) {
        fx_rack_.set_mod_rate_hz(value);
        return;
    }
    if (param_id == kFxModDepthId) {
        fx_rack_.set_mod_depth(value);
        return;
    }
    if (param_id == kFxChorusMixId) {
        fx_rack_.set_mod_mix(value);
        return;
    }
    if (param_id == kFxDelayEnableId) {
        fx_rack_.set_delay_enabled(value >= 0.5f);
        return;
    }
    if (param_id == kFxDelayMixId) {
        fx_rack_.set_delay_mix(value);
        return;
    }
    if (param_id == kFxDelayTimeId) {
        fx_rack_.set_delay_time_ms(value);
        return;
    }
    if (param_id == kFxDelayFeedbackId) {
        fx_rack_.set_delay_feedback(value);
        return;
    }
    if (param_id == kFxReverbEnableId) {
        fx_rack_.set_reverb_enabled(value >= 0.5f);
        return;
    }
    if (param_id == kFxReverbMixId) {
        fx_rack_.set_reverb_mix(value);
        return;
    }
    if (param_id == kFxReverbRoomId) {
        fx_rack_.set_reverb_room_size(value);
        return;
    }
    if (param_id == kFxReverbDecayId) {
        fx_rack_.set_reverb_decay(value);
        return;
    }

    const auto apply_volume_db = [this](std::size_t slot, float db) {
        const float clamped = clampf(db, -120.0f, 12.0f);
        const float linear =
            clamped <= -120.0f ? 0.0f
                               : clampf(std::pow(10.0f, clamped / 20.0f),
                                        0.0f, kMaxGain);
        slots_[slot].volume = linear;
        update_slot_gain(slot);
    };
    const auto apply_key_low = [this](std::size_t slot, float raw) {
        const int key = std::clamp(static_cast<int>(std::lround(raw)), 0, 127);
        slots_[slot].key_low = static_cast<uint8_t>(key);
        if (slots_[slot].key_low > slots_[slot].key_high) {
            slots_[slot].key_high = slots_[slot].key_low;
        }
    };
    const auto apply_key_high = [this](std::size_t slot, float raw) {
        const int key = std::clamp(static_cast<int>(std::lround(raw)), 0, 127);
        slots_[slot].key_high = static_cast<uint8_t>(key);
        if (slots_[slot].key_high < slots_[slot].key_low) {
            slots_[slot].key_low = slots_[slot].key_high;
        }
    };
    const auto apply_transpose = [this](std::size_t slot, float raw) {
        slots_[slot].transpose =
            std::clamp(static_cast<int>(std::lround(raw)), kMinTranspose,
                       kMaxTranspose);
    };

    if (param_id == kOrganEnableId) {
        set_slot_enabled(1, value >= 0.5f);
        return;
    }
    if (param_id == kOrganVolumeDbId) {
        apply_volume_db(1, value);
        return;
    }
    if (param_id == kOrganTransposeId) {
        apply_transpose(1, value);
        return;
    }
    if (param_id == kOrganKeyLowId) {
        apply_key_low(1, value);
        return;
    }
    if (param_id == kOrganKeyHighId) {
        apply_key_high(1, value);
        return;
    }
    if (param_id >= kOrganDrawbarBase && param_id < kOrganDrawbarEnd) {
        const int index =
            static_cast<int>(param_id - static_cast<uint32_t>(STAGE_PARAM_ORGAN_DRAWBAR_0));
        const int level = std::clamp(static_cast<int>(std::lround(value)), 0, 8);
        organ_slot_.set_drawbar(index, level);
        return;
    }
    if (param_id == kOrganPercussionId) {
        organ_slot_.set_percussion(value >= 0.5f);
        return;
    }
    if (param_id == kOrganLeslieSpeedId) {
        const int speed =
            std::clamp(static_cast<int>(std::lround(value)), 0, 2);
        organ_slot_.set_leslie_speed(speed);
        return;
    }

    if (param_id == kSynthEnableId) {
        set_slot_enabled(2, value >= 0.5f);
        return;
    }
    if (param_id == kSynthVolumeDbId) {
        apply_volume_db(2, value);
        return;
    }
    if (param_id == kSynthTransposeId) {
        apply_transpose(2, value);
        return;
    }
    if (param_id == kSynthKeyLowId) {
        apply_key_low(2, value);
        return;
    }
    if (param_id == kSynthKeyHighId) {
        apply_key_high(2, value);
        return;
    }
    if (param_id == kSynthWaveformId) {
        const int waveform = std::clamp(
            static_cast<int>(std::lround(value)),
            static_cast<int>(STAGE_SYNTH_WAVE_SINE),
            static_cast<int>(STAGE_SYNTH_WAVE_PULSE));
        synth_slot_.set_waveform(waveform);
        return;
    }
    if (param_id == kSynthCutoffHzId) {
        synth_slot_.set_cutoff_hz(clampf(value, 20.0f, 20000.0f));
        return;
    }
    if (param_id == kSynthResonanceId) {
        synth_slot_.set_resonance(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kSynthAttackMsId) {
        synth_slot_.set_attack_ms(clampf(value, 0.0f, 5000.0f));
        return;
    }
    if (param_id == kSynthReleaseMsId) {
        synth_slot_.set_release_ms(clampf(value, 0.0f, 5000.0f));
        return;
    }
    if (param_id == kSynthOsc2WaveformId) {
        const int waveform = std::clamp(
            static_cast<int>(std::lround(value)),
            static_cast<int>(STAGE_SYNTH_WAVE_SINE),
            static_cast<int>(STAGE_SYNTH_WAVE_PULSE));
        synth_slot_.set_osc2_waveform(waveform);
        return;
    }
    if (param_id == kSynthOsc2MixId) {
        synth_slot_.set_osc2_mix(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kSynthOsc2SemitonesId) {
        synth_slot_.set_osc2_semitones(clampf(value, -24.0f, 24.0f));
        return;
    }
    if (param_id == kSynthUnisonVoicesId) {
        const int voices =
            std::clamp(static_cast<int>(std::lround(value)), 1, 4);
        synth_slot_.set_unison_voices(voices);
        return;
    }
    if (param_id == kSynthUnisonDetuneId) {
        synth_slot_.set_unison_detune(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kSynthFilterEnvAmountId) {
        synth_slot_.set_filter_env_amount(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kSynthFilterEnvAttackMsId) {
        synth_slot_.set_filter_env_attack_ms(clampf(value, 0.0f, 5000.0f));
        return;
    }
    if (param_id == kSynthFilterEnvDecayMsId) {
        synth_slot_.set_filter_env_decay_ms(clampf(value, 0.0f, 5000.0f));
        return;
    }
    if (param_id == kSynthFilterEnvSustainId) {
        synth_slot_.set_filter_env_sustain(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kSynthFilterEnvReleaseMsId) {
        synth_slot_.set_filter_env_release_ms(clampf(value, 0.0f, 5000.0f));
        return;
    }
    if (param_id == kSynthDriveId) {
        synth_slot_.set_drive(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kSynthVelocitySensId) {
        synth_slot_.set_velocity_sensitivity(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kSynthLfoRateHzId) {
        synth_slot_.set_lfo_rate_hz(clampf(value, 0.05f, 20.0f));
        return;
    }
    if (param_id == kSynthLfoPitchSemitonesId) {
        synth_slot_.set_lfo_pitch_semitones(clampf(value, 0.0f, 12.0f));
        return;
    }
    if (param_id == kSynthLfoCutoffDepthId) {
        synth_slot_.set_lfo_cutoff_depth(clampf(value, 0.0f, 1.0f));
        return;
    }
}

void StageEngine::note_on(uint8_t channel, uint8_t note, uint8_t velocity,
                          bool skip_piano) noexcept {
    if (velocity == 0) {
        note_off(channel, note, skip_piano);
        return;
    }
    if (skip_piano) {
        return;
    }

    Slot& slot = slots_[0];
    if (note < slot.key_low || note > slot.key_high) {
        return;
    }
    const int transposed = static_cast<int>(note) + slot.transpose;
    if (transposed < 0 || transposed > 127) {
        return;
    }

    const double frequency =
        440.0 * std::exp2((static_cast<double>(transposed) - 69.0) / 12.0);
    const double nyquist_limit = sample_rate_ * 0.45;
    const double limited_frequency = std::min(frequency, nyquist_limit);
    const float increment =
        static_cast<float>(limited_frequency / sample_rate_);

    Voice* voice = nullptr;
    for (auto& candidate : slot.voices) {
        if (candidate.active && candidate.note == note &&
            candidate.channel == channel) {
            voice = &candidate;
            break;
        }
    }
    if (voice == nullptr) {
        for (auto& candidate : slot.voices) {
            if (!candidate.active) {
                voice = &candidate;
                break;
            }
        }
    }
    if (voice == nullptr) {
        voice = &slot.voices[0];
        for (auto& candidate : slot.voices) {
            if (candidate.age < voice->age) {
                voice = &candidate;
            }
        }
    }

    ++slot.age_counter;
    voice->active = true;
    voice->note = note;
    voice->channel = channel;
    voice->phase = 0.0f;
    voice->phase_increment = increment;
    voice->age = slot.age_counter;
    voice->envelope.reset(0.0f);
    voice->envelope.set_coefficient(attack_coefficient_);
    voice->envelope.set_target(static_cast<float>(velocity) / 127.0f);
}

void StageEngine::note_off(uint8_t channel, uint8_t note,
                           bool skip_piano) noexcept {
    if (skip_piano) {
        return;
    }
    for (auto& voice : slots_[0].voices) {
        if (voice.active && voice.note == note && voice.channel == channel) {
            voice.envelope.set_coefficient(release_coefficient_);
            voice.envelope.set_target(0.0f);
        }
    }
}

void StageEngine::all_notes_off(bool skip_piano) noexcept {
    if (skip_piano) {
        return;
    }
    for (auto& voice : slots_[0].voices) {
        if (voice.active) {
            voice.envelope.set_coefficient(release_coefficient_);
            voice.envelope.set_target(0.0f);
        }
    }
}

void StageEngine::apply_midi(const MidiEvent& event,
                             bool skip_piano) noexcept {
    if (event.size < 2) {
        return;
    }

    const uint8_t status = event.data[0];
    const uint8_t type = static_cast<uint8_t>(status & 0xF0u);
    const uint8_t channel = static_cast<uint8_t>(status & 0x0Fu);
    const uint8_t data1 = event.data[1];
    const uint8_t data2 = event.size >= 3 ? event.data[2] : 0;
    Slot& organ = slots_[1];
    Slot& synth = slots_[2];

    switch (type) {
    case 0x90u: // note on
        if (data2 == 0) {
            note_off(channel, data1, skip_piano);
            organ_slot_.note_off(channel, data1);
            synth_slot_.note_off(channel, data1);
        } else {
            note_on(channel, data1, data2, skip_piano);
            organ_slot_.note_on(channel, data1, data2, organ.key_low,
                                organ.key_high, organ.transpose);
            synth_slot_.note_on(channel, data1, data2, synth.key_low,
                                synth.key_high, synth.transpose);
        }
        break;
    case 0x80u: // note off
        note_off(channel, data1, skip_piano);
        organ_slot_.note_off(channel, data1);
        synth_slot_.note_off(channel, data1);
        break;
    case 0xB0u: // controller
        if (data1 == 120 || data1 == 123) {
            all_notes_off(skip_piano);
            organ_slot_.all_notes_off();
            synth_slot_.all_notes_off();
        }
        break;
    default:
        break;
    }
}

void StageEngine::reset_dsp_state() noexcept {
    for (auto& slot : slots_) {
        for (auto& voice : slot.voices) {
            voice.active = false;
            voice.note = 0;
            voice.channel = 0;
            voice.phase = 0.0f;
            voice.phase_increment = 0.0f;
            voice.age = 0;
            voice.envelope.reset(0.0f);
        }
        slot.age_counter = 0;
        slot.gain.reset(slot.enabled ? slot.volume : 0.0f);
    }

    master_gain_.reset(master_muted_ ? 0.0f : master_gain_value_);
    fx_rack_.reset();

    std::fill_n(piano_left_.get(), max_block_size_, 0.0f);
    std::fill_n(piano_right_.get(), max_block_size_, 0.0f);
    std::fill_n(mix_left_.get(), max_block_size_, 0.0f);
    std::fill_n(mix_right_.get(), max_block_size_, 0.0f);
    midi_staging_count_ = 0;
    organ_slot_.reset();
    synth_slot_.reset();
    organ_bypassed_ = !slots_[1].enabled;
    piano_slot_.reset();
}

int StageEngine::load_sfz(const char* sfz_path) noexcept {
    return piano_slot_.load(sfz_path, sample_rate_, max_block_size_);
}

void StageEngine::render_sample(float& left, float& right, float piano_left,
                                float piano_right) noexcept {
    float mono = 0.0f;
    float stereo_left = 0.0f;
    float stereo_right = 0.0f;

    Slot& piano_slot = slots_[0];
    const float piano_gain = piano_slot.gain.next();
    if (piano_sfz_active_) {
        stereo_left += piano_left * piano_gain;
        stereo_right += piano_right * piano_gain;
    } else {
        float slot_sum = 0.0f;
        for (auto& voice : piano_slot.voices) {
            if (!voice.active) {
                continue;
            }

            const float envelope = voice.envelope.next();
            const float phase = voice.phase;
            float sample = 0.0f;

            switch (piano_slot.waveform) {
            case Waveform::Organ:
            case Waveform::Piano:
                sample = std::sin(kTwoPi * phase) +
                         0.25f * std::sin(kTwoPi * 2.0f * phase);
                break;
            case Waveform::Synth:
                sample = 2.0f * phase - 1.0f;
                break;
            }

            slot_sum += sample * envelope;
            voice.phase += voice.phase_increment;
            if (voice.phase >= 1.0f) {
                voice.phase -= std::floor(voice.phase);
            }
            if (voice.envelope.target() <= 0.0f &&
                envelope < kSilenceThreshold) {
                voice.active = false;
            }
        }
        mono += slot_sum * piano_gain;
    }

    Slot& organ = slots_[1];
    const float organ_gain = organ.gain.next();
    if (organ.enabled) {
        float organ_left = 0.0f;
        float organ_right = 0.0f;
        organ_slot_.render_sample(organ_left, organ_right);
        stereo_left += organ_left * organ_gain;
        stereo_right += organ_right * organ_gain;
    } else if (!organ_bypassed_) {
        if (organ_gain > 1.0e-5f && organ.gain.is_smoothing()) {
            float organ_left = 0.0f;
            float organ_right = 0.0f;
            organ_slot_.render_sample(organ_left, organ_right);
            stereo_left += organ_left * organ_gain;
            stereo_right += organ_right * organ_gain;
        } else {
            organ_slot_.reset();
            organ_bypassed_ = true;
        }
    }

    Slot& synth = slots_[2];
    const float synth_gain = synth.gain.next();
    if (synth.enabled ||
        (synth.gain.is_smoothing() && synth_gain > 1.0e-5f)) {
        float synth_left = 0.0f;
        float synth_right = 0.0f;
        synth_slot_.render_sample(synth_left, synth_right);
        stereo_left += synth_left * synth_gain;
        stereo_right += synth_right * synth_gain;
    }

    left = mono + stereo_left;
    right = mono + stereo_right;
}

extern "C" STAGE_API StageEngine* stage_create(double sample_rate,
                                               uint32_t max_block_size) {
    if (!std::isfinite(sample_rate) || sample_rate <= 0.0 ||
        max_block_size == 0) {
        return nullptr;
    }
    if (sample_rate > 1.0e6 || max_block_size > 65536) {
        return nullptr;
    }

    try {
        return new StageEngine(sample_rate, max_block_size);
    } catch (...) {
        return nullptr;
    }
}

extern "C" STAGE_API void stage_destroy(StageEngine* engine) { delete engine; }

extern "C" STAGE_API void stage_reset(StageEngine* engine) {
    if (engine != nullptr) {
        engine->reset_requested_.store(true, std::memory_order_release);
    }
}

extern "C" STAGE_API bool stage_push_midi(StageEngine* engine,
                                          uint32_t frame_offset,
                                          const uint8_t* data, uint32_t size) {
    if (engine == nullptr || data == nullptr || size == 0 || size > 3) {
        return false;
    }

    MidiEvent event;
    event.frame_offset = frame_offset;
    event.size = static_cast<uint8_t>(size);
    for (uint32_t index = 0; index < size; ++index) {
        event.data[index] = data[index];
    }
    return engine->midi_queue_.try_push(event);
}

extern "C" STAGE_API bool stage_set_param(StageEngine* engine,
                                          uint32_t param_id, float value) {
    if (engine == nullptr || !std::isfinite(value) ||
        !is_known_param(param_id)) {
        return false;
    }

    const ParamEvent event{param_id, value};
    return engine->param_queue_.try_push(event);
}

extern "C" STAGE_API void stage_process(StageEngine* engine, float* out_left,
                                        float* out_right,
                                        uint32_t num_frames) {
    if (engine == nullptr || out_left == nullptr || out_right == nullptr ||
        num_frames == 0) {
        return;
    }

    const uint32_t frames = std::min(num_frames, engine->max_block_size_);

    if (engine->reset_requested_.exchange(false, std::memory_order_acq_rel)) {
        engine->reset_dsp_state();
    }

    ParamEvent param_event;
    while (engine->param_queue_.try_pop(param_event)) {
        engine->apply_param(param_event.param_id, param_event.value);
    }

    engine->midi_staging_count_ = 0;
    MidiEvent midi_event;
    while (engine->midi_staging_count_ < engine->midi_staging_.size() &&
           engine->midi_queue_.try_pop(midi_event)) {
        if (midi_event.frame_offset >= frames) {
            midi_event.frame_offset = frames - 1;
        }
        engine->midi_staging_[engine->midi_staging_count_] = midi_event;
        ++engine->midi_staging_count_;
    }

    // sfizz requires events to be delay-ordered. The producer queue does not
    // guarantee that frame offsets are monotonic, so sort the staged events
    // with an allocation-free stable insertion sort. Stable order preserves
    // the relative order of events sharing a frame offset.
    for (std::size_t index = 1; index < engine->midi_staging_count_;
         ++index) {
        MidiEvent key = engine->midi_staging_[index];
        std::size_t position = index;
        while (position > 0 &&
               engine->midi_staging_[position - 1].frame_offset >
                   key.frame_offset) {
            engine->midi_staging_[position] =
                engine->midi_staging_[position - 1];
            --position;
        }
        engine->midi_staging_[position] = key;
    }

    // Publish the active piano instance for this block and pick it up once.
    engine->piano_slot_.begin_block(frames);
    const bool sfz_active = engine->piano_slot_.has_instrument();
    if (sfz_active && !engine->piano_sfz_active_) {
        // The instrument was just published. Kill any fallback piano voices
        // so they cannot reappear if the SFZ is later replaced.
        for (auto& voice : engine->slots_[0].voices) {
            voice.active = false;
        }
        engine->slots_[0].age_counter = 0;
    }
    engine->piano_sfz_active_ = sfz_active;

    if (sfz_active) {
        const Slot& piano = engine->slots_[0];
        for (std::size_t index = 0; index < engine->midi_staging_count_;
             ++index) {
            const MidiEvent& event = engine->midi_staging_[index];
            engine->piano_slot_.dispatch_midi(
                event.frame_offset, event.data.data(), event.size,
                piano.key_low, piano.key_high, piano.transpose);
        }
        engine->piano_slot_.render(engine->piano_left_.get(),
                                   engine->piano_right_.get(), frames);
    }

    std::size_t next_midi = 0;
    for (uint32_t frame = 0; frame < frames; ++frame) {
        while (next_midi < engine->midi_staging_count_ &&
               engine->midi_staging_[next_midi].frame_offset <= frame) {
            engine->apply_midi(engine->midi_staging_[next_midi], sfz_active);
            ++next_midi;
        }

        const float piano_left =
            sfz_active ? engine->piano_left_[frame] : 0.0f;
        const float piano_right =
            sfz_active ? engine->piano_right_[frame] : 0.0f;

        float left = 0.0f;
        float right = 0.0f;
        engine->render_sample(left, right, piano_left, piano_right);
        engine->mix_left_[frame] = left;
        engine->mix_right_[frame] = right;
    }

    // FX rack sits after the slot sum and before the smoothed master gain.
    engine->fx_rack_.process(engine->mix_left_.get(),
                             engine->mix_right_.get(), frames);

    for (uint32_t frame = 0; frame < frames; ++frame) {
        const float master = engine->master_gain_.next();
        out_left[frame] = soft_clip(engine->mix_left_[frame] * master);
        out_right[frame] = soft_clip(engine->mix_right_[frame] * master);
    }

    for (uint32_t frame = frames; frame < num_frames; ++frame) {
        out_left[frame] = 0.0f;
        out_right[frame] = 0.0f;
    }
}

extern "C" STAGE_API int stage_load_sfz(StageEngine* engine,
                                        const char* sfz_path) {
    if (engine == nullptr || sfz_path == nullptr || sfz_path[0] == '\0') {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }

    // Worker/control thread only. The new instance is fully constructed and
    // loaded before it is published to the audio thread.
    return engine->load_sfz(sfz_path);
}
