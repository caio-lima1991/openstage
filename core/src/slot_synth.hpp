// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "param_smoother.hpp"

#include <array>
#include <cstdint>

namespace openstage {

/**
 * Lightweight deterministic subtractive synth slot.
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

    explicit SynthSlot(double sample_rate) noexcept;

    SynthSlot(const SynthSlot&) = delete;
    SynthSlot& operator=(const SynthSlot&) = delete;

    void set_enabled(bool enabled) noexcept;
    bool enabled() const noexcept { return enabled_; }

    void set_waveform(int waveform) noexcept;
    void set_cutoff_hz(float cutoff_hz) noexcept;
    void set_resonance(float resonance) noexcept;
    void set_attack_ms(float attack_ms) noexcept;
    void set_release_ms(float release_ms) noexcept;

    void note_on(uint8_t channel, uint8_t note, uint8_t velocity,
                 int key_low, int key_high, int transpose) noexcept;
    void note_off(uint8_t channel, uint8_t note) noexcept;
    void all_notes_off() noexcept;

    /** Render one stereo sample using smoothed filter parameters. */
    void render_sample(float& left, float& right) noexcept;

    /** Audio thread: clear voices, envelopes and filter state. */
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

    struct Voice {
        bool active{false};
        uint8_t note{0};
        uint8_t channel{0};
        float phase{0.0f};
        float phase_increment{0.0f};
        float triangle_state{0.0f};
        float velocity_gain{1.0f};
        float envelope{0.0f};
        float envelope_step{0.0f};
        EnvelopeStage stage{EnvelopeStage::Idle};
        float filter_ic1{0.0f};
        float filter_ic2{0.0f};
        uint64_t age{0};
    };

    static float poly_blep(float phase, float increment) noexcept;
    static float waveform_sample(int waveform, float phase, float increment,
                                 float& triangle_state) noexcept;

    void start_note(Voice& voice, uint8_t channel, uint8_t note,
                    uint8_t velocity, float phase_increment) noexcept;
    void begin_release(Voice& voice, float release_ms) noexcept;
    void kill_all_voices() noexcept;
    float attack_step_for_ms(float attack_ms) const noexcept;
    float decay_step() const noexcept;
    float release_step_for(Voice& voice, float release_ms) const noexcept;

    double sample_rate_;
    bool enabled_{true};
    int waveform_{1}; // saw
    float cutoff_hz_{8000.0f};
    float resonance_{0.0f};
    float attack_ms_{5.0f};
    float release_ms_{150.0f};

    ParamSmoother cutoff_smoother_{};
    ParamSmoother resonance_smoother_{};

    std::array<Voice, kMaxVoices> voices_{};
    uint64_t age_counter_{0};
};

} // namespace openstage
