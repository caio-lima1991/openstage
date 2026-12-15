// SPDX-License-Identifier: GPL-3.0-or-later

#include "openstage/stage_dsp.h"

#include "param_smoother.hpp"
#include "slot_piano.hpp"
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
    return id == kFxDriveId || id == kFxDelayMixId || id == kFxReverbMixId ||
           id == kFxChorusMixId;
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
    void reset_dsp_state() noexcept;
    int load_sfz(const char* sfz_path) noexcept;
    void render_sample(float& left, float& right, float piano_left,
                       float piano_right) noexcept;

    double sample_rate_;
    uint32_t max_block_size_;

    std::array<Slot, kSlotCount> slots_{};
    openstage::ParamSmoother master_gain_{};
    openstage::ParamSmoother drive_{};
    openstage::ParamSmoother delay_mix_{};
    openstage::ParamSmoother reverb_mix_{};
    openstage::ParamSmoother chorus_mix_{};
    float master_gain_value_{1.0f};
    bool master_muted_{false};
    float attack_coefficient_{1.0f};
    float release_coefficient_{1.0f};

    openstage::SpscRingBuffer<MidiEvent, kMidiQueueCapacity> midi_queue_{};
    openstage::SpscRingBuffer<ParamEvent, kParamQueueCapacity> param_queue_{};
    std::array<MidiEvent, kMidiQueueCapacity> midi_staging_{};
    std::size_t midi_staging_count_{0};

    std::unique_ptr<float[]> delay_left_{};
    std::unique_ptr<float[]> delay_right_{};
    std::size_t delay_size_{0};
    std::size_t delay_mask_{0};
    std::size_t delay_index_{0};
    std::size_t chorus_tap_{0};
    std::size_t reverb_tap_{0};
    std::size_t delay_tap_{0};

    openstage::PianoSlot piano_slot_{};
    std::unique_ptr<float[]> piano_left_{};
    std::unique_ptr<float[]> piano_right_{};
    bool piano_sfz_active_{false};

    std::atomic<bool> reset_requested_{false};
};

StageEngine::StageEngine(double sample_rate, uint32_t max_block_size)
    : sample_rate_(sample_rate), max_block_size_(max_block_size) {
    attack_coefficient_ =
        openstage::ParamSmoother::coefficient_for(sample_rate_, kEnvelopeAttackMs);
    release_coefficient_ = openstage::ParamSmoother::coefficient_for(
        sample_rate_, kEnvelopeReleaseMs);

    master_gain_.configure(sample_rate_, kParamSmoothingMs);
    master_gain_.reset(master_gain_value_);
    drive_.configure(sample_rate_, kParamSmoothingMs);
    drive_.reset(0.0f);
    delay_mix_.configure(sample_rate_, kParamSmoothingMs);
    delay_mix_.reset(0.0f);
    reverb_mix_.configure(sample_rate_, kParamSmoothingMs);
    reverb_mix_.reset(0.0f);
    chorus_mix_.configure(sample_rate_, kParamSmoothingMs);
    chorus_mix_.reset(0.0f);

    slots_[0].waveform = Waveform::Piano;
    slots_[1].waveform = Waveform::Organ;
    slots_[2].waveform = Waveform::Synth;
    for (auto& slot : slots_) {
        slot.gain.configure(sample_rate_, kParamSmoothingMs);
        slot.gain.reset(slot.enabled ? slot.volume : 0.0f);
    }

    double desired_delay_samples = sample_rate_ * 0.5;
    if (desired_delay_samples < 2.0) {
        desired_delay_samples = 2.0;
    }
    std::size_t size = 1;
    while (static_cast<double>(size) < desired_delay_samples) {
        size <<= 1;
    }
    delay_size_ = size;
    delay_mask_ = size - 1;
    delay_left_ = std::make_unique<float[]>(size);
    delay_right_ = std::make_unique<float[]>(size);
    std::fill_n(delay_left_.get(), size, 0.0f);
    std::fill_n(delay_right_.get(), size, 0.0f);

    piano_left_ = std::make_unique<float[]>(max_block_size_);
    piano_right_ = std::make_unique<float[]>(max_block_size_);
    std::fill_n(piano_left_.get(), max_block_size_, 0.0f);
    std::fill_n(piano_right_.get(), max_block_size_, 0.0f);

    const auto make_tap = [this](double seconds) noexcept {
        double samples = sample_rate_ * seconds;
        if (samples < 1.0) {
            samples = 1.0;
        }
        std::size_t tap = static_cast<std::size_t>(samples);
        if (tap >= delay_size_) {
            tap = delay_size_ - 1;
        }
        return tap;
    };
    chorus_tap_ = make_tap(0.011);
    reverb_tap_ = make_tap(0.043);
    delay_tap_ = make_tap(0.230);
}

void StageEngine::update_master_gain() noexcept {
    master_gain_.set_target(master_muted_ ? 0.0f : master_gain_value_);
}

void StageEngine::update_slot_gain(std::size_t slot) noexcept {
    Slot& target = slots_[slot];
    target.gain.set_target(target.enabled ? target.volume : 0.0f);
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
        slots_[slot].enabled = value >= 0.5f;
        update_slot_gain(slot);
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
    if (param_id == kFxDriveId) {
        drive_.set_target(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kFxDelayMixId) {
        delay_mix_.set_target(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kFxReverbMixId) {
        reverb_mix_.set_target(clampf(value, 0.0f, 1.0f));
        return;
    }
    if (param_id == kFxChorusMixId) {
        chorus_mix_.set_target(clampf(value, 0.0f, 1.0f));
        return;
    }
}

void StageEngine::note_on(uint8_t channel, uint8_t note, uint8_t velocity,
                          bool skip_piano) noexcept {
    if (velocity == 0) {
        note_off(channel, note, skip_piano);
        return;
    }

    for (std::size_t slot_index = 0; slot_index < kSlotCount; ++slot_index) {
        if (skip_piano && slot_index == 0) {
            continue;
        }
        Slot& slot = slots_[slot_index];
        if (note < slot.key_low || note > slot.key_high) {
            continue;
        }
        const int transposed = static_cast<int>(note) + slot.transpose;
        if (transposed < 0 || transposed > 127) {
            continue;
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
}

void StageEngine::note_off(uint8_t channel, uint8_t note,
                           bool skip_piano) noexcept {
    for (std::size_t slot_index = 0; slot_index < kSlotCount; ++slot_index) {
        if (skip_piano && slot_index == 0) {
            continue;
        }
        for (auto& voice : slots_[slot_index].voices) {
            if (voice.active && voice.note == note &&
                voice.channel == channel) {
                voice.envelope.set_coefficient(release_coefficient_);
                voice.envelope.set_target(0.0f);
            }
        }
    }
}

void StageEngine::all_notes_off(bool skip_piano) noexcept {
    for (std::size_t slot_index = 0; slot_index < kSlotCount; ++slot_index) {
        if (skip_piano && slot_index == 0) {
            continue;
        }
        for (auto& voice : slots_[slot_index].voices) {
            if (voice.active) {
                voice.envelope.set_coefficient(release_coefficient_);
                voice.envelope.set_target(0.0f);
            }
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

    switch (type) {
    case 0x90u: // note on
        if (data2 == 0) {
            note_off(channel, data1, skip_piano);
        } else {
            note_on(channel, data1, data2, skip_piano);
        }
        break;
    case 0x80u: // note off
        note_off(channel, data1, skip_piano);
        break;
    case 0xB0u: // controller
        if (data1 == 120 || data1 == 123) {
            all_notes_off(skip_piano);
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
    drive_.reset(drive_.target());
    delay_mix_.reset(delay_mix_.target());
    reverb_mix_.reset(reverb_mix_.target());
    chorus_mix_.reset(chorus_mix_.target());

    std::fill_n(delay_left_.get(), delay_size_, 0.0f);
    std::fill_n(delay_right_.get(), delay_size_, 0.0f);
    std::fill_n(piano_left_.get(), max_block_size_, 0.0f);
    std::fill_n(piano_right_.get(), max_block_size_, 0.0f);
    delay_index_ = 0;
    midi_staging_count_ = 0;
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

    for (std::size_t slot_index = 0; slot_index < kSlotCount; ++slot_index) {
        Slot& slot = slots_[slot_index];
        const float slot_gain = slot.gain.next();

        if (slot_index == 0 && piano_sfz_active_) {
            stereo_left += piano_left * slot_gain;
            stereo_right += piano_right * slot_gain;
            continue;
        }

        float slot_sum = 0.0f;

        for (auto& voice : slot.voices) {
            if (!voice.active) {
                continue;
            }

            const float envelope = voice.envelope.next();
            const float phase = voice.phase;
            float sample = 0.0f;

            switch (slot.waveform) {
            case Waveform::Piano:
                sample = std::sin(kTwoPi * phase) +
                         0.25f * std::sin(kTwoPi * 2.0f * phase);
                break;
            case Waveform::Organ:
                sample = std::sin(kTwoPi * phase) +
                         0.30f * std::sin(kTwoPi * 3.0f * phase) +
                         0.15f * std::sin(kTwoPi * 5.0f * phase);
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

        mono += slot_sum * slot_gain;
    }

    const float master = master_gain_.next();
    mono *= master;
    stereo_left *= master;
    stereo_right *= master;

    float input_left = mono + stereo_left;
    float input_right = mono + stereo_right;

    const float drive = drive_.next();
    if (drive > 0.0f) {
        const float pre_gain = 1.0f + drive * 7.0f;
        const float post_gain = 1.0f / (1.0f + drive * 3.0f);
        input_left = soft_clip(input_left * pre_gain) * post_gain;
        input_right = soft_clip(input_right * pre_gain) * post_gain;
    }

    const float chorus_mix = chorus_mix_.next();
    const float reverb_mix = reverb_mix_.next();
    const float delay_mix = delay_mix_.next();

    const std::size_t mask = delay_mask_;
    const std::size_t chorus_index =
        (delay_index_ + delay_size_ - chorus_tap_) & mask;
    const std::size_t reverb_index =
        (delay_index_ + delay_size_ - reverb_tap_) & mask;
    const std::size_t delay_tap_index =
        (delay_index_ + delay_size_ - delay_tap_) & mask;

    const float chorus_l = delay_left_[chorus_index];
    const float chorus_r = delay_right_[chorus_index];
    const float reverb_l = delay_left_[reverb_index];
    const float reverb_r = delay_right_[reverb_index];
    const float delay_l = delay_left_[delay_tap_index];
    const float delay_r = delay_right_[delay_tap_index];

    const float wet_l =
        chorus_mix * chorus_l + reverb_mix * reverb_l + delay_mix * delay_l;
    const float wet_r =
        chorus_mix * chorus_r + reverb_mix * reverb_r + delay_mix * delay_r;

    const float feedback = 0.25f * (delay_mix + reverb_mix);
    delay_left_[delay_index_] = input_left + feedback * delay_l;
    delay_right_[delay_index_] = input_right + feedback * delay_r;
    delay_index_ = (delay_index_ + 1) & mask;

    left = soft_clip(input_left + wet_l);
    right = soft_clip(input_right + wet_r);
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
        out_left[frame] = left;
        out_right[frame] = right;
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
