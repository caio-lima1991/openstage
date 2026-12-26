// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.model

import kotlinx.serialization.Serializable

/** Leslie rotor speed values matching [StageLeslieSpeed] in stage_dsp.h. */
@Serializable
enum class LeslieSpeed {
    SLOW,
    FAST,
    STOP,
}

/** Oscillator waveforms matching [StageSynthWaveform] in stage_dsp.h. */
@Serializable
enum class SynthWaveform {
    SINE,
    SAW,
    SQUARE,
    TRIANGLE,
    PULSE,
}

/** Modulation types matching [StageFxModType] in stage_dsp.h. */
@Serializable
enum class FxModType {
    CHORUS,
    TREMOLO,
    PHASER,
}

/** Piano slot (SFZ instrument loaded through stage_load_sfz). */
@Serializable
data class PianoSlot(
    val enabled: Boolean = true,
    val volumeDb: Float = -3.0f,
    val transpose: Int = 0,
    val keyRangeLow: Int = 0,
    val keyRangeHigh: Int = 127,
    val sfzPath: String? = null,
)

/** Organ slot (setBfree tonewheel organ). */
@Serializable
data class OrganSlot(
    val enabled: Boolean = false,
    val volumeDb: Float = -3.0f,
    val transpose: Int = 0,
    val keyRangeLow: Int = 0,
    val keyRangeHigh: Int = 127,
    val drawbars: List<Int> = DEFAULT_DRAWBARS,
    val percussionEnabled: Boolean = false,
    val leslieSpeed: LeslieSpeed = LeslieSpeed.SLOW,
) {
    companion object {
        /** Upper manual default: 8, 8, 6, 0, 0, 0, 0, 0, 0. */
        val DEFAULT_DRAWBARS: List<Int> = listOf(8, 8, 6, 0, 0, 0, 0, 0, 0)
    }
}

/** Synth slot (built-in PolyBLEP virtual-analog subtractive synth). */
@Serializable
data class SynthSlot(
    val enabled: Boolean = false,
    val volumeDb: Float = -3.0f,
    val transpose: Int = 0,
    val keyRangeLow: Int = 0,
    val keyRangeHigh: Int = 127,
    val waveform: SynthWaveform = SynthWaveform.SAW,
    val cutoffHz: Float = 8000.0f,
    val resonance: Float = 0.2f,
    val attackMs: Float = 5.0f,
    val releaseMs: Float = 120.0f,
    val osc2Waveform: SynthWaveform = SynthWaveform.SAW,
    val osc2Mix: Float = 0.0f,
    val osc2Semitones: Float = 0.0f,
    val unisonVoices: Int = 1,
    val unisonDetune: Float = 0.0f,
    val filterEnvAmount: Float = 0.0f,
    val filterEnvAttackMs: Float = 5.0f,
    val filterEnvDecayMs: Float = 300.0f,
    val filterEnvSustain: Float = 0.3f,
    val filterEnvReleaseMs: Float = 200.0f,
    val drive: Float = 0.0f,
    val velocitySensitivity: Float = 1.0f,
    val lfoRateHz: Float = 5.0f,
    val lfoPitchSemitones: Float = 0.0f,
    val lfoCutoffDepth: Float = 0.0f,
)

/** Three-band equalizer stage. */
@Serializable
data class EqSettings(
    val enabled: Boolean = true,
    val lowDb: Float = 0.0f,
    val midDb: Float = 0.0f,
    val highDb: Float = 0.0f,
)

/** Overdrive/distortion stage. */
@Serializable
data class DriveSettings(
    val enabled: Boolean = true,
    val drive: Float = 0.0f,
    val mix: Float = 1.0f,
)

/** Chorus/tremolo/phaser modulation stage. */
@Serializable
data class ModSettings(
    val enabled: Boolean = false,
    val type: FxModType = FxModType.CHORUS,
    val rateHz: Float = 0.5f,
    val depth: Float = 0.5f,
    val mix: Float = 0.5f,
)

/** Stereo delay stage. */
@Serializable
data class DelaySettings(
    val enabled: Boolean = false,
    val timeMs: Float = 300.0f,
    val feedback: Float = 0.3f,
    val mix: Float = 0.25f,
)

/** Reverb stage. */
@Serializable
data class ReverbSettings(
    val enabled: Boolean = false,
    val roomSize: Float = 0.5f,
    val decay: Float = 0.5f,
    val mix: Float = 0.25f,
)

/** Global FX rack configuration. */
@Serializable
data class FxSettings(
    val enabled: Boolean = true,
    val eq: EqSettings = EqSettings(),
    val drive: DriveSettings = DriveSettings(),
    val mod: ModSettings = ModSettings(),
    val delay: DelaySettings = DelaySettings(),
    val reverb: ReverbSettings = ReverbSettings(),
)

/**
 * A complete stage setup: master gain plus the three fixed instrument slots,
 * the FX rack and optional MIDI CC bindings.
 */
@Serializable
data class Performance(
    val schemaVersion: Int = CURRENT_SCHEMA_VERSION,
    val name: String = "Untitled",
    val masterGainDb: Float = 0.0f,
    val piano: PianoSlot = PianoSlot(),
    val organ: OrganSlot = OrganSlot(),
    val synth: SynthSlot = SynthSlot(),
    val fx: FxSettings = FxSettings(),
    val midiCc: MidiCcMap = MidiCcMap(),
) {
    /** Returns a validated deep copy with a new name. */
    fun cloneWithName(newName: String): Performance {
        val copy = copy(
            name = newName,
            organ = organ.copy(drawbars = organ.drawbars.toList()),
        )
        PerformanceValidator.requireValid(copy)
        return copy
    }

    /** Returns a validated copy with the requested fields changed. */
    fun validatedCopy(transform: Performance.() -> Performance): Performance {
        val copy = transform()
        PerformanceValidator.requireValid(copy)
        return copy
    }

    companion object {
        const val CURRENT_SCHEMA_VERSION: Int = 1
    }
}
