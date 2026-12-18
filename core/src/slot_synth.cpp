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
constexpr float kTwoPiHarmonicScale = 0.25f;

float clampf(float value, float lo, float hi) noexcept {
    return std::min(std::max(value, lo), hi);
}

} // namespace

SynthSlot::SynthSlot(double sample_rate) noexcept
    : sample_rate_(sample_rate > 0.0 ? sample_rate : 48000.0) {
    cutoff_smoother_.configure(sample_rate_, kDefaultSmoothingMs);
    cutoff_smoother_.reset(cutoff_hz_);
    resonance_smoother_.configure(sample_rate_, kDefaultSmoothingMs);
    resonance_smoother_.reset(resonance_);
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
                begin_release(voice, kDisableReleaseMs);
            }
        }
    } else {
        // Drop any voices that were frozen while the slot was bypassed.
        kill_all_voices();
        cutoff_smoother_.reset(cutoff_hz_);
        resonance_smoother_.reset(resonance_);
    }
}

void SynthSlot::set_waveform(int waveform) noexcept {
    int value = waveform;
    if (value < STAGE_SYNTH_WAVE_SINE || value > STAGE_SYNTH_WAVE_TRIANGLE) {
        value = STAGE_SYNTH_WAVE_SINE;
    }
    if (value == waveform_) {
        return;
    }
    waveform_ = value;
    if (value == STAGE_SYNTH_WAVE_TRIANGLE) {
        // The triangle is integrated from a band-limited square; seed the
        // integrator with the value matching each voice's current phase so a
        // live waveform change does not introduce a transient.
        for (auto& voice : voices_) {
            if (!voice.active) {
                continue;
            }
            voice.triangle_state =
                voice.phase < 0.5f ? voice.phase : 1.0f - voice.phase;
        }
    }
}

void SynthSlot::set_cutoff_hz(float cutoff_hz) noexcept {
    cutoff_hz_ = clampf(cutoff_hz, kMinCutoff, kMaxCutoffParam);
    cutoff_smoother_.set_target(cutoff_hz_);
}

void SynthSlot::set_resonance(float resonance) noexcept {
    resonance_ = clampf(resonance, kMinResonance, kMaxResonance);
    resonance_smoother_.set_target(resonance_);
}

void SynthSlot::set_attack_ms(float attack_ms) noexcept {
    attack_ms_ = clampf(attack_ms, kMinEnvelopeMs, kMaxEnvelopeMs);
}

void SynthSlot::set_release_ms(float release_ms) noexcept {
    release_ms_ = clampf(release_ms, kMinEnvelopeMs, kMaxEnvelopeMs);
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
    voice.active = true;
    voice.channel = channel;
    voice.note = note;
    voice.phase = 0.0f;
    voice.phase_increment = phase_increment;
    voice.triangle_state = 0.0f;
    voice.velocity_gain =
        clampf(static_cast<float>(velocity) / 127.0f, 0.0f, 1.0f);
    voice.filter_ic1 = 0.0f;
    voice.filter_ic2 = 0.0f;
    voice.age = ++age_counter_;

    if (attack_ms_ <= 0.0f) {
        voice.envelope = 1.0f;
        voice.envelope_step = decay_step();
        voice.stage = EnvelopeStage::Decay;
    } else {
        voice.envelope = 0.0f;
        voice.envelope_step = attack_step_for_ms(attack_ms_);
        voice.stage = EnvelopeStage::Attack;
    }
}

void SynthSlot::begin_release(Voice& voice, float release_ms) noexcept {
    if (!voice.active) {
        return;
    }
    voice.envelope_step = release_step_for(voice, release_ms);
    if (voice.envelope <= 0.0f || !(release_ms > 0.0f)) {
        voice.envelope = 0.0f;
        voice.stage = EnvelopeStage::Idle;
        voice.active = false;
        return;
    }
    voice.stage = EnvelopeStage::Release;
}

void SynthSlot::kill_all_voices() noexcept {
    for (auto& voice : voices_) {
        voice.active = false;
        voice.note = 0;
        voice.channel = 0;
        voice.phase = 0.0f;
        voice.phase_increment = 0.0f;
        voice.triangle_state = 0.0f;
        voice.velocity_gain = 1.0f;
        voice.envelope = 0.0f;
        voice.envelope_step = 0.0f;
        voice.stage = EnvelopeStage::Idle;
        voice.filter_ic1 = 0.0f;
        voice.filter_ic2 = 0.0f;
        voice.age = 0;
    }
    age_counter_ = 0;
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
            begin_release(voice, release_ms_);
        }
    }
}

void SynthSlot::all_notes_off() noexcept {
    for (auto& voice : voices_) {
        if (voice.active) {
            begin_release(voice, release_ms_);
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
    cutoff_smoother_.reset(cutoff_hz_);
    resonance_smoother_.reset(resonance_);
}

void SynthSlot::render_sample(float& left, float& right) noexcept {
    const float cutoff = cutoff_smoother_.next();
    const float resonance = resonance_smoother_.next();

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

    const float max_cutoff =
        std::min(kMaxCutoffParam, static_cast<float>(sample_rate_) * 0.45f);
    const float limited_cutoff = clampf(cutoff, kMinCutoff, max_cutoff);
    const float g =
        std::tan(kPi * limited_cutoff / static_cast<float>(sample_rate_));
    const float k = 2.0f * (1.0f - 0.95f * clampf(resonance, 0.0f, 1.0f));
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1;
    const float a3 = g * a2;

    float sum = 0.0f;
    for (auto& voice : voices_) {
        if (!voice.active) {
            continue;
        }

        const float osc = waveform_sample(
            waveform_, voice.phase, voice.phase_increment,
            voice.triangle_state);

        // Transposed state-variable low-pass filter (Cytomic/TPT form).
        const float v3 = osc - voice.filter_ic2;
        const float v1 = a1 * voice.filter_ic1 + a2 * v3;
        const float v2 =
            voice.filter_ic2 + a2 * voice.filter_ic1 + a3 * v3;
        voice.filter_ic1 = 2.0f * v1 - voice.filter_ic1;
        voice.filter_ic2 = 2.0f * v2 - voice.filter_ic2;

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

        // Scale before mixing so a full 24-voice chord keeps headroom.
        sum += v2 * envelope * voice.velocity_gain * kTwoPiHarmonicScale;

        voice.phase += voice.phase_increment;
        if (voice.phase >= 1.0f) {
            voice.phase -= std::floor(voice.phase);
            if (waveform_ == STAGE_SYNTH_WAVE_TRIANGLE) {
                // The integrated square returns to zero over one cycle;
                // resetting avoids accumulated rounding drift.
                voice.triangle_state = 0.0f;
            }
        }
    }

    left = sum;
    right = sum;
}

} // namespace openstage
