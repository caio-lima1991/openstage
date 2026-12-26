// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "param_smoother.hpp"

#include <array>
#include <cstdint>

namespace openstage {

/**
 * Lightweight deterministic virtual-analog subtractive synth slot.
 *
 * Features two PolyBLEP oscillators, unison with stereo spread, a zero-delay
 * TPT state-variable low-pass filter with drive, dedicated amplitude and
 * filter ADSR envelopes, velocity sensitivity and one global LFO.
 *
 * The voice pool is fixed at construction time (OPENSTAGE_SYNTH_MAX_VOICES,
 * default 24) and no dynamic allocation happens in any method. All MIDI and
 * parameter methods are designed to be called from the audio thread.
 */
class SynthSlot {
public:
#ifndef OPENSTAGE_SYNTH_MAX_VOICES
#  define OPENSTAGE_SYNTH_MAX_VOICES 24
#endif
    static constexpr int kMaxVoices = OPENSTAGE_SYNTH_MAX_VOICES;
    static constexpr int kMaxUnison = 4;

    explicit SynthSlot(double sample_rate) noexcept;

    SynthSlot(const SynthSlot&) = delete;
    SynthSlot& operator=(const SynthSlot&) = delete;

    void set_enabled(bool enabled) noexcept;
    bool enabled() const noexcept { return enabled_; }

    void set_waveform(int waveform) noexcept;
    void set_osc2_waveform(int waveform) noexcept;
    void set_osc2_mix(float mix) noexcept;
    void set_osc2_semitones(float semitones) noexcept;
    void set_unison_voices(int voices) noexcept;
    void set_unison_detune(float detune) noexcept;
    void set_cutoff_hz(float cutoff_hz) noexcept;
    void set_resonance(float resonance) noexcept;
    void set_drive(float drive) noexcept;
    void set_attack_ms(float attack_ms) noexcept;
    void set_release_ms(float release_ms) noexcept;
    void set_filter_env_amount(float amount) noexcept;
    void set_filter_env_attack_ms(float attack_ms) noexcept;
    void set_filter_env_decay_ms(float decay_ms) noexcept;
    void set_filter_env_sustain(float sustain) noexcept;
    void set_filter_env_release_ms(float release_ms) noexcept;
    void set_velocity_sensitivity(float sensitivity) noexcept;
    void set_lfo_rate_hz(float rate_hz) noexcept;
    void set_lfo_pitch_semitones(float semitones) noexcept;
    void set_lfo_cutoff_depth(float depth) noexcept;

    void note_on(uint8_t channel, uint8_t note, uint8_t velocity,
                 int key_low, int key_high, int transpose) noexcept;
    void note_off(uint8_t channel, uint8_t note) noexcept;
    void all_notes_off() noexcept;

    /** Render one stereo sample using smoothed filter and modulation state. */
    void render_sample(float& left, float& right) noexcept;

    /** Audio thread: clear voices, envelopes, LFO and filter state. */
    void reset() noexcept;

    bool has_active_voices() const noexcept;

private:
    enum class EnvelopeStage : uint8_t {
        Idle,
        Attack,
        Decay,
        Sustain,
        Release,
    };

    struct UnisonLayer {
        float phase1{0.0f};
        float phase2{0.0f};
        float triangle_state1{0.0f};
        float triangle_state2{0.0f};
        float pan_position{0.0f}; // -1..+1, shared by detune and pan spread
    };

    struct Voice {
        bool active{false};
        uint8_t note{0};
        uint8_t channel{0};
        uint8_t unison_count{1};
        float phase_increment{0.0f};
        float velocity_gain{1.0f};
        float velocity_norm{0.0f};
        float envelope{0.0f};
        float envelope_step{0.0f};
        EnvelopeStage stage{EnvelopeStage::Idle};
        float filter_envelope{0.0f};
        float filter_envelope_step{0.0f};
        EnvelopeStage filter_stage{EnvelopeStage::Idle};
        float unison_gain{1.0f};
        // Stereo TPT state-variable filter state. The filter is linear, so
        // filtering the pan-weighted unison sum once per channel is
        // equivalent to filtering every layer separately while halving the
        // filter cost for 4-voice unison.
        float filter_left_ic1{0.0f};
        float filter_left_ic2{0.0f};
        float filter_right_ic1{0.0f};
        float filter_right_ic2{0.0f};
        uint64_t age{0};
        std::array<UnisonLayer, kMaxUnison> layers{};
    };

    static float poly_blep(float phase, float increment) noexcept;
    static float waveform_sample(int waveform, float phase, float increment,
                                 float& triangle_state) noexcept;

    void start_note(Voice& voice, uint8_t channel, uint8_t note,
                    uint8_t velocity, float phase_increment) noexcept;
    void begin_release(Voice& voice, float amp_release_ms,
                       float filter_release_ms) noexcept;
    void kill_all_voices() noexcept;
    void reset_smoothers() noexcept;

    float attack_step_for_ms(float attack_ms) const noexcept;
    float decay_step() const noexcept;
    float release_step_for(Voice& voice, float release_ms) const noexcept;
    float filter_attack_step_for_ms(float attack_ms) const noexcept;
    float filter_decay_step() const noexcept;
    float filter_release_step_for(Voice& voice, float release_ms) const noexcept;

    double sample_rate_;
    bool enabled_{true};
    int waveform_{1};       // osc 1: saw
    int osc2_waveform_{1};  // osc 2: saw
    int unison_voices_{1};
    float cutoff_hz_{8000.0f};
    float resonance_{0.0f};
    float osc2_mix_{0.0f};
    float osc2_semitones_{0.0f};
    float unison_detune_{0.0f};
    float drive_{0.0f};
    float attack_ms_{5.0f};
    float release_ms_{150.0f};
    float filter_env_amount_{0.0f};
    float filter_env_attack_ms_{5.0f};
    float filter_env_decay_ms_{300.0f};
    float filter_env_sustain_{0.3f};
    float filter_env_release_ms_{200.0f};
    float velocity_sensitivity_{1.0f};
    float lfo_rate_hz_{5.0f};
    float lfo_pitch_semitones_{0.0f};
    float lfo_cutoff_depth_{0.0f};
    float lfo_phase_{0.0f};

    ParamSmoother cutoff_smoother_{};
    ParamSmoother resonance_smoother_{};
    ParamSmoother osc2_mix_smoother_{};
    ParamSmoother osc2_semitones_smoother_{};
    ParamSmoother unison_detune_smoother_{};
    ParamSmoother drive_smoother_{};
    ParamSmoother filter_env_amount_smoother_{};
    ParamSmoother velocity_sensitivity_smoother_{};
    ParamSmoother lfo_rate_smoother_{};
    ParamSmoother lfo_pitch_smoother_{};
    ParamSmoother lfo_cutoff_smoother_{};

    std::array<Voice, kMaxVoices> voices_{};
    uint64_t age_counter_{0};
};

} // namespace openstage
