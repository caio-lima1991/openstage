// SPDX-License-Identifier: GPL-3.0-or-later

#include "slot_synth.hpp"

#include "openstage/stage_dsp.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace openstage {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kSustainLevel = 0.75f;
constexpr float kDecayMs = 120.0f;
constexpr float kDisableReleaseMs = 5.0f;
constexpr float kDefaultSmoothingMs = 8.0f;
constexpr float kMinCutoff = 20.0f;
constexpr float kMaxCutoffParam = 20000.0f;
constexpr float kMinResonance = 0.0f;
constexpr float kMaxResonance = 1.0f;
constexpr float kMinEnvelopeMs = 0.0f;
constexpr float kMaxEnvelopeMs = 5000.0f;
constexpr float kMinLfoRateHz = 0.05f;
constexpr float kMaxLfoRateHz = 20.0f;
constexpr float kMaxLfoPitchSemitones = 12.0f;
constexpr float kTwoPiHarmonicScale = 0.25f;
constexpr float kMaxPhaseIncrement = 0.45f;
constexpr float kFilterStateLimit = 8.0f;
constexpr float kResonanceDamping = 0.96f;
constexpr float kMinFilterK = 0.05f;
constexpr float kUnisonMaxCents = 25.0f;
constexpr float kDetuneRatioPerCent = 0.69314718056f / 1200.0f;
constexpr float kFilterEnvOctaves = 4.0f;
constexpr float kLfoCutoffOctaves = 2.0f;
constexpr float kVelocityCutoffOctaves = 2.0f;

float clampf(float value, float lo, float hi) noexcept {
    if (!std::isfinite(value)) {
        return lo;
    }
    return std::min(std::max(value, lo), hi);
}

float soft_clip(float value) noexcept {
    const float x = clampf(value, -3.0f, 3.0f);
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

float filter_step(float input, float a1, float a2, float a3,
                  float& ic1, float& ic2) noexcept {
    ic1 = clampf(ic1, -kFilterStateLimit, kFilterStateLimit);
    ic2 = clampf(ic2, -kFilterStateLimit, kFilterStateLimit);
    const float v3 = input - ic2;
    const float v1 = a1 * ic1 + a2 * v3;
    const float v2 = ic2 + a2 * ic1 + a3 * v3;
    float output = clampf(v2, -kFilterStateLimit, kFilterStateLimit);
    float next_ic1 = 2.0f * v1 - ic1;
    float next_ic2 = 2.0f * v2 - ic2;
    if (!std::isfinite(output) || !std::isfinite(next_ic1) ||
        !std::isfinite(next_ic2)) {
        ic1 = 0.0f;
        ic2 = 0.0f;
        return 0.0f;
    }
    ic1 = clampf(next_ic1, -kFilterStateLimit, kFilterStateLimit);
    ic2 = clampf(next_ic2, -kFilterStateLimit, kFilterStateLimit);
    return output;
}

} // namespace

SynthSlot::SynthSlot(double sample_rate) noexcept
    : sample_rate_(sample_rate > 0.0 ? sample_rate : 48000.0) {
    reset_smoothers();
    for (auto& voice : voices_) {
        voice = Voice{};
    }
}

void SynthSlot::reset_smoothers() noexcept {
    const auto configure = [this](ParamSmoother& smoother, float initial) {
        smoother.configure(sample_rate_, kDefaultSmoothingMs);
        smoother.reset(initial);
    };
    configure(cutoff_smoother_, cutoff_hz_);
    configure(resonance_smoother_, resonance_);
    configure(osc2_mix_smoother_, osc2_mix_);
    configure(osc2_semitones_smoother_, osc2_semitones_);
    configure(unison_detune_smoother_, unison_detune_);
    configure(drive_smoother_, drive_);
    configure(filter_env_amount_smoother_, filter_env_amount_);
    configure(velocity_sensitivity_smoother_, velocity_sensitivity_);
    configure(lfo_rate_smoother_, lfo_rate_hz_);
    configure(lfo_pitch_smoother_, lfo_pitch_semitones_);
    configure(lfo_cutoff_smoother_, lfo_cutoff_depth_);
}

void SynthSlot::set_enabled(bool enabled) noexcept {
    if (enabled_ == enabled) {
        return;
    }
    enabled_ = enabled;
    if (!enabled_) {
        // Release voices quickly so the engine gain fade can finish without
        // leaving a long release tail when the slot is skipped.
        for (auto& voice : voices_) {
            if (voice.active) {
                begin_release(voice, kDisableReleaseMs, kDisableReleaseMs);
            }
        }
    } else {
        // Drop any voices that were frozen while the slot was bypassed.
        kill_all_voices();
        reset_smoothers();
    }
}

void SynthSlot::set_waveform(int waveform) noexcept {
    int value = waveform;
    if (value < STAGE_SYNTH_WAVE_SINE || value > STAGE_SYNTH_WAVE_PULSE) {
        value = STAGE_SYNTH_WAVE_SINE;
    }
    if (value == waveform_) {
        return;
    }
    waveform_ = value;
    if (value == STAGE_SYNTH_WAVE_TRIANGLE) {
        // Seed the integrated-square state with the value matching each
        // oscillator's current phase so a live waveform change is transient
        // free.
        for (auto& voice : voices_) {
            if (!voice.active) {
                continue;
            }
            const int count = std::clamp(
                static_cast<int>(voice.unison_count), 1, kMaxUnison);
            for (int layer_index = 0; layer_index < count; ++layer_index) {
                auto& layer = voice.layers[static_cast<std::size_t>(layer_index)];
                layer.triangle_state1 =
                    layer.phase1 < 0.5f ? layer.phase1 : 1.0f - layer.phase1;
            }
        }
    }
}

void SynthSlot::set_osc2_waveform(int waveform) noexcept {
    int value = waveform;
    if (value < STAGE_SYNTH_WAVE_SINE || value > STAGE_SYNTH_WAVE_PULSE) {
        value = STAGE_SYNTH_WAVE_SINE;
    }
    if (value == osc2_waveform_) {
        return;
    }
    osc2_waveform_ = value;
    if (value == STAGE_SYNTH_WAVE_TRIANGLE) {
        for (auto& voice : voices_) {
            if (!voice.active) {
                continue;
            }
            const int count = std::clamp(
                static_cast<int>(voice.unison_count), 1, kMaxUnison);
            for (int layer_index = 0; layer_index < count; ++layer_index) {
                auto& layer = voice.layers[static_cast<std::size_t>(layer_index)];
                layer.triangle_state2 =
                    layer.phase2 < 0.5f ? layer.phase2 : 1.0f - layer.phase2;
            }
        }
    }
}

void SynthSlot::set_osc2_mix(float mix) noexcept {
    osc2_mix_ = clampf(mix, 0.0f, 1.0f);
    osc2_mix_smoother_.set_target(osc2_mix_);
}

void SynthSlot::set_osc2_semitones(float semitones) noexcept {
    osc2_semitones_ = clampf(semitones, -24.0f, 24.0f);
    osc2_semitones_smoother_.set_target(osc2_semitones_);
}

void SynthSlot::set_unison_voices(int voices) noexcept {
    unison_voices_ = std::clamp(voices, 1, kMaxUnison);
}

void SynthSlot::set_unison_detune(float detune) noexcept {
    unison_detune_ = clampf(detune, 0.0f, 1.0f);
    unison_detune_smoother_.set_target(unison_detune_);
}

void SynthSlot::set_cutoff_hz(float cutoff_hz) noexcept {
    cutoff_hz_ = clampf(cutoff_hz, kMinCutoff, kMaxCutoffParam);
    cutoff_smoother_.set_target(cutoff_hz_);
}

void SynthSlot::set_resonance(float resonance) noexcept {
    resonance_ = clampf(resonance, kMinResonance, kMaxResonance);
    resonance_smoother_.set_target(resonance_);
}

void SynthSlot::set_drive(float drive) noexcept {
    drive_ = clampf(drive, 0.0f, 1.0f);
    drive_smoother_.set_target(drive_);
}

void SynthSlot::set_attack_ms(float attack_ms) noexcept {
    attack_ms_ = clampf(attack_ms, kMinEnvelopeMs, kMaxEnvelopeMs);
}

void SynthSlot::set_release_ms(float release_ms) noexcept {
    release_ms_ = clampf(release_ms, kMinEnvelopeMs, kMaxEnvelopeMs);
}

void SynthSlot::set_filter_env_amount(float amount) noexcept {
    filter_env_amount_ = clampf(amount, 0.0f, 1.0f);
    filter_env_amount_smoother_.set_target(filter_env_amount_);
}

void SynthSlot::set_filter_env_attack_ms(float attack_ms) noexcept {
    filter_env_attack_ms_ = clampf(attack_ms, kMinEnvelopeMs, kMaxEnvelopeMs);
}

void SynthSlot::set_filter_env_decay_ms(float decay_ms) noexcept {
    filter_env_decay_ms_ = clampf(decay_ms, kMinEnvelopeMs, kMaxEnvelopeMs);
}

void SynthSlot::set_filter_env_sustain(float sustain) noexcept {
    filter_env_sustain_ = clampf(sustain, 0.0f, 1.0f);
}

void SynthSlot::set_filter_env_release_ms(float release_ms) noexcept {
    filter_env_release_ms_ = clampf(release_ms, kMinEnvelopeMs, kMaxEnvelopeMs);
}

void SynthSlot::set_velocity_sensitivity(float sensitivity) noexcept {
    velocity_sensitivity_ = clampf(sensitivity, 0.0f, 1.0f);
    velocity_sensitivity_smoother_.set_target(velocity_sensitivity_);
}

void SynthSlot::set_lfo_rate_hz(float rate_hz) noexcept {
    lfo_rate_hz_ = clampf(rate_hz, kMinLfoRateHz, kMaxLfoRateHz);
    lfo_rate_smoother_.set_target(lfo_rate_hz_);
}

void SynthSlot::set_lfo_pitch_semitones(float semitones) noexcept {
    lfo_pitch_semitones_ = clampf(semitones, 0.0f, kMaxLfoPitchSemitones);
    lfo_pitch_smoother_.set_target(lfo_pitch_semitones_);
}

void SynthSlot::set_lfo_cutoff_depth(float depth) noexcept {
    lfo_cutoff_depth_ = clampf(depth, 0.0f, 1.0f);
    lfo_cutoff_smoother_.set_target(lfo_cutoff_depth_);
}

float SynthSlot::attack_step_for_ms(float attack_ms) const noexcept {
    if (!(attack_ms > 0.0f)) {
        return 1.0f;
    }
    const float samples =
        static_cast<float>(sample_rate_) * attack_ms * 0.001f;
    if (samples <= 1.0f) {
        return 1.0f;
    }
    return 1.0f / samples;
}

float SynthSlot::decay_step() const noexcept {
    const float samples =
        static_cast<float>(sample_rate_) * kDecayMs * 0.001f;
    if (samples <= 1.0f) {
        return 1.0f;
    }
    return (1.0f - kSustainLevel) / samples;
}

float SynthSlot::release_step_for(Voice& voice, float release_ms) const noexcept {
    if (!(release_ms > 0.0f) || voice.envelope <= 0.0f) {
        return 1.0f;
    }
    const float samples =
        static_cast<float>(sample_rate_) * release_ms * 0.001f;
    if (samples <= 1.0f) {
        return voice.envelope;
    }
    return voice.envelope / samples;
}

float SynthSlot::filter_attack_step_for_ms(float attack_ms) const noexcept {
    if (!(attack_ms > 0.0f)) {
        return 1.0f;
    }
    const float samples =
        static_cast<float>(sample_rate_) * attack_ms * 0.001f;
    if (samples <= 1.0f) {
        return 1.0f;
    }
    return 1.0f / samples;
}

float SynthSlot::filter_decay_step() const noexcept {
    const float span = 1.0f - clampf(filter_env_sustain_, 0.0f, 1.0f);
    if (!(span > 0.0f) || !(filter_env_decay_ms_ > 0.0f)) {
        return 0.0f;
    }
    const float samples =
        static_cast<float>(sample_rate_) * filter_env_decay_ms_ * 0.001f;
    if (samples <= 1.0f) {
        return span;
    }
    return span / samples;
}

float SynthSlot::filter_release_step_for(Voice& voice,
                                         float release_ms) const noexcept {
    if (!(release_ms > 0.0f) || voice.filter_envelope <= 0.0f) {
        return 1.0f;
    }
    const float samples =
        static_cast<float>(sample_rate_) * release_ms * 0.001f;
    if (samples <= 1.0f) {
        return voice.filter_envelope;
    }
    return voice.filter_envelope / samples;
}

float SynthSlot::poly_blep(float phase, float increment) noexcept {
    if (!(increment > 0.0f)) {
        return 0.0f;
    }
    if (phase < increment) {
        const float t = phase / increment;
        return t + t - t * t - 1.0f;
    }
    if (phase > 1.0f - increment) {
        const float t = (phase - 1.0f) / increment;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

float SynthSlot::waveform_sample(int waveform, float phase, float increment,
                                 float& triangle_state) noexcept {
    switch (waveform) {
    case STAGE_SYNTH_WAVE_SAW: {
        return 2.0f * phase - 1.0f - poly_blep(phase, increment);
    }
    case STAGE_SYNTH_WAVE_SQUARE: {
        float value = phase < 0.5f ? 1.0f : -1.0f;
        value += poly_blep(phase, increment);
        float shifted = phase + 0.5f;
        if (shifted >= 1.0f) {
            shifted -= 1.0f;
        }
        value -= poly_blep(shifted, increment);
        return value;
    }
    case STAGE_SYNTH_WAVE_PULSE: {
        // Fixed 25% pulse with zero DC offset and PolyBLEP at both edges.
        constexpr float kWidth = 0.25f;
        constexpr float kHigh = 0.75f;
        constexpr float kLow = -0.25f;
        constexpr float kHalfStep = 0.5f * (kHigh - kLow);
        float value = phase < kWidth ? kHigh : kLow;
        value += poly_blep(phase, increment) * kHalfStep;
        float shifted = phase - kWidth;
        if (shifted < 0.0f) {
            shifted += 1.0f;
        }
        value -= poly_blep(shifted, increment) * kHalfStep;
        return value;
    }
    case STAGE_SYNTH_WAVE_TRIANGLE: {
        float square = phase < 0.5f ? 1.0f : -1.0f;
        square += poly_blep(phase, increment);
        float shifted = phase + 0.5f;
        if (shifted >= 1.0f) {
            shifted -= 1.0f;
        }
        square -= poly_blep(shifted, increment);
        triangle_state += square * increment;
        // PolyBLEP rounding trims the peak-to-peak integral of the square by
        // 4*increment/3; compensate so the triangle stays centred at zero DC
        // with full +-1 amplitude at every pitch.
        const float half_span = 0.5f - (2.0f / 3.0f) * increment;
        const float scale =
            half_span > 1.0e-4f ? 2.0f / half_span : 4.0f;
        return triangle_state * scale - 1.0f;
    }
    case STAGE_SYNTH_WAVE_SINE:
    default:
        return std::sin(kTwoPi * phase);
    }
}

void SynthSlot::start_note(Voice& voice, uint8_t channel, uint8_t note,
                           uint8_t velocity, float phase_increment) noexcept {
    voice = Voice{};
    voice.active = true;
    voice.channel = channel;
    voice.note = note;
    voice.phase_increment = phase_increment;
    voice.velocity_norm =
        clampf(static_cast<float>(velocity) / 127.0f, 0.0f, 1.0f);
    const float sensitivity = clampf(velocity_sensitivity_, 0.0f, 1.0f);
    voice.velocity_gain =
        (1.0f - sensitivity) + sensitivity * voice.velocity_norm;
    voice.age = ++age_counter_;

    const int count = std::clamp(unison_voices_, 1, kMaxUnison);
    voice.unison_count = static_cast<uint8_t>(count);
    voice.unison_gain = 1.0f / std::sqrt(static_cast<float>(count));
    for (int layer_index = 0; layer_index < kMaxUnison; ++layer_index) {
        auto& layer = voice.layers[static_cast<std::size_t>(layer_index)];
        if (layer_index >= count) {
            continue;
        }
        const float position =
            count == 1 ? 0.0f
                       : (2.0f * static_cast<float>(layer_index) /
                              static_cast<float>(count - 1) -
                          1.0f);
        layer.pan_position = position;
        // Offset the phase of unison layers so wide detuned voices do not
        // start with a hard sum transient.
        const float seed_phase = count > 1
                                     ? static_cast<float>(layer_index) /
                                           static_cast<float>(count)
                                     : 0.0f;
        layer.phase1 = seed_phase;
        layer.phase2 = seed_phase;
        if (waveform_ == STAGE_SYNTH_WAVE_TRIANGLE) {
            layer.triangle_state1 =
                seed_phase < 0.5f ? seed_phase : 1.0f - seed_phase;
        }
        if (osc2_waveform_ == STAGE_SYNTH_WAVE_TRIANGLE) {
            layer.triangle_state2 =
                seed_phase < 0.5f ? seed_phase : 1.0f - seed_phase;
        }
    }

    if (attack_ms_ <= 0.0f) {
        voice.envelope = 1.0f;
        voice.envelope_step = decay_step();
        voice.stage = EnvelopeStage::Decay;
    } else {
        voice.envelope = 0.0f;
        voice.envelope_step = attack_step_for_ms(attack_ms_);
        voice.stage = EnvelopeStage::Attack;
    }

    const float filter_sustain = clampf(filter_env_sustain_, 0.0f, 1.0f);
    if (filter_env_attack_ms_ <= 0.0f) {
        voice.filter_envelope = 1.0f;
        if (filter_sustain >= 1.0f) {
            voice.filter_stage = EnvelopeStage::Sustain;
        } else {
            voice.filter_envelope_step = filter_decay_step();
            voice.filter_stage = EnvelopeStage::Decay;
        }
    } else {
        voice.filter_envelope = 0.0f;
        voice.filter_envelope_step =
            filter_attack_step_for_ms(filter_env_attack_ms_);
        voice.filter_stage = EnvelopeStage::Attack;
    }
}

void SynthSlot::begin_release(Voice& voice, float amp_release_ms,
                              float filter_release_ms) noexcept {
    if (!voice.active) {
        return;
    }
    voice.envelope_step = release_step_for(voice, amp_release_ms);
    if (voice.envelope <= 0.0f || !(amp_release_ms > 0.0f)) {
        voice.envelope = 0.0f;
        voice.stage = EnvelopeStage::Idle;
        voice.active = false;
        voice.filter_envelope = 0.0f;
        voice.filter_stage = EnvelopeStage::Idle;
        return;
    }
    voice.stage = EnvelopeStage::Release;

    if (voice.filter_envelope <= 0.0f || !(filter_release_ms > 0.0f)) {
        voice.filter_envelope = 0.0f;
        voice.filter_stage = EnvelopeStage::Idle;
    } else {
        voice.filter_envelope_step =
            filter_release_step_for(voice, filter_release_ms);
        voice.filter_stage = EnvelopeStage::Release;
    }
}

void SynthSlot::kill_all_voices() noexcept {
    for (auto& voice : voices_) {
        voice = Voice{};
    }
    age_counter_ = 0;
    lfo_phase_ = 0.0f;
}

void SynthSlot::note_on(uint8_t channel, uint8_t note, uint8_t velocity,
                        int key_low, int key_high, int transpose) noexcept {
    if (!enabled_ || velocity == 0) {
        return;
    }
    if (note < key_low || note > key_high) {
        return;
    }
    const int transposed = static_cast<int>(note) + transpose;
    if (transposed < 0 || transposed > 127) {
        return;
    }

    const double frequency =
        440.0 * std::exp2((static_cast<double>(transposed) - 69.0) / 12.0);
    const double nyquist_limit = sample_rate_ * 0.45;
    const double limited = std::min(frequency, nyquist_limit);
    const float increment = static_cast<float>(limited / sample_rate_);

    Voice* voice = nullptr;
    for (auto& candidate : voices_) {
        if (candidate.active && candidate.note == note &&
            candidate.channel == channel) {
            voice = &candidate;
            break;
        }
    }
    if (voice == nullptr) {
        for (auto& candidate : voices_) {
            if (!candidate.active) {
                voice = &candidate;
                break;
            }
        }
    }
    if (voice == nullptr) {
        voice = &voices_[0];
        for (auto& candidate : voices_) {
            if (candidate.age < voice->age) {
                voice = &candidate;
            }
        }
    }
    start_note(*voice, channel, note, velocity, increment);
}

void SynthSlot::note_off(uint8_t channel, uint8_t note) noexcept {
    for (auto& voice : voices_) {
        if (voice.active && voice.note == note && voice.channel == channel &&
            voice.stage != EnvelopeStage::Release) {
            begin_release(voice, release_ms_, filter_env_release_ms_);
        }
    }
}

void SynthSlot::all_notes_off() noexcept {
    for (auto& voice : voices_) {
        if (voice.active) {
            begin_release(voice, release_ms_, filter_env_release_ms_);
        }
    }
}

bool SynthSlot::has_active_voices() const noexcept {
    for (const auto& voice : voices_) {
        if (voice.active) {
            return true;
        }
    }
    return false;
}

void SynthSlot::reset() noexcept {
    kill_all_voices();
    reset_smoothers();
}

void SynthSlot::render_sample(float& left, float& right) noexcept {
    const float cutoff = cutoff_smoother_.next();
    const float resonance = resonance_smoother_.next();
    const float osc2_mix = osc2_mix_smoother_.next();
    const float osc2_semitones = osc2_semitones_smoother_.next();
    const float unison_detune = unison_detune_smoother_.next();
    const float drive = drive_smoother_.next();
    const float filter_env_amount = filter_env_amount_smoother_.next();
    const float velocity_sensitivity =
        velocity_sensitivity_smoother_.next();
    const float lfo_rate = lfo_rate_smoother_.next();
    const float lfo_pitch = lfo_pitch_smoother_.next();
    const float lfo_cutoff = lfo_cutoff_smoother_.next();

    bool any_active = false;
    for (const auto& voice : voices_) {
        if (voice.active) {
            any_active = true;
            break;
        }
    }
    if (!any_active) {
        left = 0.0f;
        right = 0.0f;
        return;
    }

    const float sample_rate = static_cast<float>(sample_rate_);
    const float max_cutoff =
        std::min(kMaxCutoffParam, sample_rate * 0.45f);
    const float base_cutoff = clampf(cutoff, kMinCutoff, max_cutoff);
    const float filter_k = std::max(
        kMinFilterK,
        2.0f * (1.0f - kResonanceDamping * clampf(resonance, 0.0f, 1.0f)));

    lfo_phase_ += lfo_rate / sample_rate;
    if (lfo_phase_ >= 1.0f) {
        lfo_phase_ -= std::floor(lfo_phase_);
    }
    const float lfo_value = std::sin(kTwoPi * lfo_phase_);
    const float lfo_pitch_ratio =
        lfo_pitch > 1.0e-5f ? std::exp2(lfo_value * lfo_pitch / 12.0f) : 1.0f;
    const float osc2_ratio =
        std::fabs(osc2_semitones) > 1.0e-5f
            ? std::exp2(osc2_semitones / 12.0f)
            : 1.0f;

    const float mix = clampf(osc2_mix, 0.0f, 1.0f);
    const float inv_mix = 1.0f - mix;
    const float unison_detune_clamped = clampf(unison_detune, 0.0f, 1.0f);
    const float detune_cents = unison_detune_clamped * kUnisonMaxCents;
    const float pan_width = 0.35f + 0.65f * unison_detune_clamped;
    const bool drive_active = drive > 1.0e-4f;
    const float drive_gain = 1.0f + 7.0f * clampf(drive, 0.0f, 1.0f);
    const float drive_compensation =
        1.0f / (1.0f + 2.0f * clampf(drive, 0.0f, 1.0f));

    float sum_left = 0.0f;
    float sum_right = 0.0f;

    for (auto& voice : voices_) {
        if (!voice.active) {
            continue;
        }

        float envelope = voice.envelope;
        switch (voice.stage) {
        case EnvelopeStage::Attack:
            envelope += voice.envelope_step;
            if (envelope >= 1.0f) {
                envelope = 1.0f;
                voice.stage = EnvelopeStage::Decay;
                voice.envelope_step = decay_step();
            }
            break;
        case EnvelopeStage::Decay:
            envelope -= voice.envelope_step;
            if (envelope <= kSustainLevel) {
                envelope = kSustainLevel;
                voice.stage = EnvelopeStage::Sustain;
            }
            break;
        case EnvelopeStage::Sustain:
            break;
        case EnvelopeStage::Release:
            envelope -= voice.envelope_step;
            if (envelope <= 0.0f) {
                envelope = 0.0f;
                voice.stage = EnvelopeStage::Idle;
                voice.active = false;
            }
            break;
        case EnvelopeStage::Idle:
        default:
            voice.active = false;
            envelope = 0.0f;
            break;
        }
        voice.envelope = envelope;
        if (!voice.active) {
            continue;
        }

        float filter_envelope = voice.filter_envelope;
        switch (voice.filter_stage) {
        case EnvelopeStage::Attack:
            filter_envelope += voice.filter_envelope_step;
            if (filter_envelope >= 1.0f) {
                filter_envelope = 1.0f;
                const float sustain = clampf(filter_env_sustain_, 0.0f, 1.0f);
                if (sustain >= 1.0f) {
                    voice.filter_stage = EnvelopeStage::Sustain;
                } else {
                    voice.filter_stage = EnvelopeStage::Decay;
                    voice.filter_envelope_step = filter_decay_step();
                }
            }
            break;
        case EnvelopeStage::Decay:
            filter_envelope -= voice.filter_envelope_step;
            {
                const float sustain = clampf(filter_env_sustain_, 0.0f, 1.0f);
                if (filter_envelope <= sustain) {
                    filter_envelope = sustain;
                    voice.filter_stage = EnvelopeStage::Sustain;
                }
            }
            break;
        case EnvelopeStage::Sustain:
            break;
        case EnvelopeStage::Release:
            filter_envelope -= voice.filter_envelope_step;
            if (filter_envelope <= 0.0f) {
                filter_envelope = 0.0f;
                voice.filter_stage = EnvelopeStage::Idle;
            }
            break;
        case EnvelopeStage::Idle:
        default:
            filter_envelope = 0.0f;
            break;
        }
        voice.filter_envelope = filter_envelope;

        float octaves = filter_env_amount * filter_envelope * kFilterEnvOctaves;
        if (std::fabs(lfo_cutoff) > 1.0e-5f) {
            octaves += lfo_value * lfo_cutoff * kLfoCutoffOctaves;
        }
        if (std::fabs(velocity_sensitivity) > 1.0e-5f) {
            octaves += velocity_sensitivity * (voice.velocity_norm - 0.5f) *
                       kVelocityCutoffOctaves;
        }
        float voice_cutoff = base_cutoff;
        if (std::fabs(octaves) > 1.0e-6f) {
            voice_cutoff =
                base_cutoff * std::exp2(clampf(octaves, -6.0f, 6.0f));
        }
        voice_cutoff = clampf(voice_cutoff, kMinCutoff, max_cutoff);
        const float g = std::tan(kPi * voice_cutoff / sample_rate);
        const float a1 = 1.0f / (1.0f + g * (g + filter_k));
        const float a2 = g * a1;
        const float a3 = g * a2;

        const int count = std::clamp(
            static_cast<int>(voice.unison_count), 1, kMaxUnison);
        float voice_left = 0.0f;
        float voice_right = 0.0f;
        for (int layer_index = 0; layer_index < count; ++layer_index) {
            auto& layer = voice.layers[static_cast<std::size_t>(layer_index)];
            const float detune_ratio =
                1.0f + layer.pan_position * detune_cents * kDetuneRatioPerCent;
            const float inc1 = clampf(
                voice.phase_increment * detune_ratio * lfo_pitch_ratio,
                0.0f, kMaxPhaseIncrement);
            const float inc2 =
                clampf(inc1 * osc2_ratio, 0.0f, kMaxPhaseIncrement);

            const float osc1 = waveform_sample(
                waveform_, layer.phase1, inc1, layer.triangle_state1);
            const float osc2 = waveform_sample(
                osc2_waveform_, layer.phase2, inc2, layer.triangle_state2);
            float input = osc1 * inv_mix + osc2 * mix;
            if (drive_active) {
                input = soft_clip(input * drive_gain) * drive_compensation;
            }

            const float pan = clampf(layer.pan_position * pan_width, -1.0f, 1.0f);
            voice_left += input * (pan > 0.0f ? 1.0f - pan : 1.0f);
            voice_right += input * (pan < 0.0f ? 1.0f + pan : 1.0f);

            layer.phase1 += inc1;
            if (layer.phase1 >= 1.0f) {
                layer.phase1 -= std::floor(layer.phase1);
                if (waveform_ == STAGE_SYNTH_WAVE_TRIANGLE) {
                    layer.triangle_state1 = 0.0f;
                }
            }
            layer.phase2 += inc2;
            if (layer.phase2 >= 1.0f) {
                layer.phase2 -= std::floor(layer.phase2);
                if (osc2_waveform_ == STAGE_SYNTH_WAVE_TRIANGLE) {
                    layer.triangle_state2 = 0.0f;
                }
            }
        }

        // Zero-delay feedback TPT state-variable low-pass filter (Cytomic
        // form) with bounded state for high resonance safety. Because the
        // filter is linear, running it on the pan-weighted unison sum yields
        // the same result as per-layer filters at a fraction of the cost.
        const float output_left = filter_step(
            voice_left, a1, a2, a3, voice.filter_left_ic1,
            voice.filter_left_ic2);
        const float output_right = filter_step(
            voice_right, a1, a2, a3, voice.filter_right_ic1,
            voice.filter_right_ic2);
        const float amplitude = envelope * voice.velocity_gain *
                                voice.unison_gain * kTwoPiHarmonicScale;
        sum_left += output_left * amplitude;
        sum_right += output_right * amplitude;
    }

    left = std::isfinite(sum_left) ? sum_left : 0.0f;
    right = std::isfinite(sum_right) ? sum_right : 0.0f;
}

} // namespace openstage
