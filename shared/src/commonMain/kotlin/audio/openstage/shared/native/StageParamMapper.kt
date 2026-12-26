// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.native

import audio.openstage.shared.model.FxModType
import audio.openstage.shared.model.LeslieSpeed
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PerformanceValidator
import audio.openstage.shared.model.SynthWaveform
import kotlin.math.pow

/**
 * Pure common-code mapping from [Performance] to the numeric parameter ids
 * exposed by `stage_dsp.h`. Both the Linux cinterop bridge and the Android
 * JNI bridge use this single source of truth so a performance sounds the same
 * across platforms.
 */
object StageParamMapper {
    // Master.
    const val MASTER_GAIN: UInt = 0u
    const val MASTER_MUTE: UInt = 1u

    // Generic slot block (piano uses the generic block).
    const val SLOT_VOLUME_BASE: UInt = 100u
    const val SLOT_VOLUME_PIANO: UInt = 100u
    const val SLOT_ENABLE_BASE: UInt = 110u
    const val SLOT_ENABLE_PIANO: UInt = 110u
    const val SLOT_KEY_LOW_BASE: UInt = 120u
    const val SLOT_KEY_LOW_PIANO: UInt = 120u
    const val SLOT_KEY_HIGH_BASE: UInt = 130u
    const val SLOT_KEY_HIGH_PIANO: UInt = 130u
    const val SLOT_TRANSPOSE_BASE: UInt = 140u
    const val SLOT_TRANSPOSE_PIANO: UInt = 140u

    // FX rack.
    const val FX_DRIVE: UInt = 200u
    const val FX_DELAY_MIX: UInt = 201u
    const val FX_REVERB_MIX: UInt = 202u
    const val FX_MOD_MIX: UInt = 203u
    const val FX_EQ_ENABLE: UInt = 204u
    const val FX_EQ_LOW_DB: UInt = 205u
    const val FX_EQ_MID_DB: UInt = 206u
    const val FX_EQ_HIGH_DB: UInt = 207u
    const val FX_DRIVE_ENABLE: UInt = 208u
    const val FX_DRIVE_MIX: UInt = 209u
    const val FX_MOD_ENABLE: UInt = 210u
    const val FX_MOD_TYPE: UInt = 211u
    const val FX_MOD_RATE_HZ: UInt = 212u
    const val FX_MOD_DEPTH: UInt = 213u
    const val FX_DELAY_ENABLE: UInt = 214u
    const val FX_DELAY_TIME_MS: UInt = 215u
    const val FX_DELAY_FEEDBACK: UInt = 216u
    const val FX_REVERB_ENABLE: UInt = 217u
    const val FX_REVERB_ROOM_SIZE: UInt = 218u
    const val FX_REVERB_DECAY: UInt = 219u
    const val FX_ENABLE: UInt = 220u

    // Organ slot.
    const val ORGAN_ENABLE: UInt = 300u
    const val ORGAN_VOLUME_DB: UInt = 301u
    const val ORGAN_TRANSPOSE: UInt = 302u
    const val ORGAN_KEY_LOW: UInt = 303u
    const val ORGAN_KEY_HIGH: UInt = 304u
    const val ORGAN_DRAWBAR_BASE: UInt = 305u
    const val ORGAN_PERCUSSION: UInt = 314u
    const val ORGAN_LESLIE_SPEED: UInt = 315u

    // Synth slot.
    const val SYNTH_ENABLE: UInt = 400u
    const val SYNTH_VOLUME_DB: UInt = 401u
    const val SYNTH_TRANSPOSE: UInt = 402u
    const val SYNTH_KEY_LOW: UInt = 403u
    const val SYNTH_KEY_HIGH: UInt = 404u
    const val SYNTH_WAVEFORM: UInt = 405u
    const val SYNTH_CUTOFF_HZ: UInt = 406u
    const val SYNTH_RESONANCE: UInt = 407u
    const val SYNTH_ATTACK_MS: UInt = 408u
    const val SYNTH_RELEASE_MS: UInt = 409u
    const val SYNTH_OSC2_WAVEFORM: UInt = 410u
    const val SYNTH_OSC2_MIX: UInt = 411u
    const val SYNTH_OSC2_SEMITONES: UInt = 412u
    const val SYNTH_UNISON_VOICES: UInt = 413u
    const val SYNTH_UNISON_DETUNE: UInt = 414u
    const val SYNTH_FILTER_ENV_AMOUNT: UInt = 415u
    const val SYNTH_FILTER_ENV_ATTACK_MS: UInt = 416u
    const val SYNTH_FILTER_ENV_DECAY_MS: UInt = 417u
    const val SYNTH_FILTER_ENV_SUSTAIN: UInt = 418u
    const val SYNTH_FILTER_ENV_RELEASE_MS: UInt = 419u
    const val SYNTH_DRIVE: UInt = 420u
    const val SYNTH_VELOCITY_SENS: UInt = 421u
    const val SYNTH_LFO_RATE_HZ: UInt = 422u
    const val SYNTH_LFO_PITCH_SEMITONES: UInt = 423u
    const val SYNTH_LFO_CUTOFF_DEPTH: UInt = 424u

    fun dbToLinearGain(db: Float): Float {
        if (!db.isFinite()) return 0.0f
        if (db <= -120.0f) return 0.0f
        return 10.0.pow(db / 20.0).toFloat().coerceIn(0.0f, 4.0f)
    }

    fun boolValue(enabled: Boolean): Float = if (enabled) 1.0f else 0.0f

    fun leslieSpeedValue(speed: LeslieSpeed): Float = when (speed) {
        LeslieSpeed.SLOW -> 0.0f
        LeslieSpeed.FAST -> 1.0f
        LeslieSpeed.STOP -> 2.0f
    }

    fun waveformValue(waveform: SynthWaveform): Float = when (waveform) {
        SynthWaveform.SINE -> 0.0f
        SynthWaveform.SAW -> 1.0f
        SynthWaveform.SQUARE -> 2.0f
        SynthWaveform.TRIANGLE -> 3.0f
        SynthWaveform.PULSE -> 4.0f
    }

    fun fxModTypeValue(type: FxModType): Float = when (type) {
        FxModType.CHORUS -> 0.0f
        FxModType.TREMOLO -> 1.0f
        FxModType.PHASER -> 2.0f
    }

    /** Produces the complete ordered list of stage_set_param calls for [performance]. */
    fun parameterCalls(performance: Performance): List<Pair<UInt, Float>> {
        PerformanceValidator.requireValid(performance)
        val calls = mutableListOf<Pair<UInt, Float>>()
        fun add(id: UInt, value: Float) {
            calls += id to value
        }

        add(MASTER_GAIN, dbToLinearGain(performance.masterGainDb))

        // Piano slot uses the generic slot parameter block.
        val piano = performance.piano
        add(SLOT_ENABLE_PIANO, boolValue(piano.enabled))
        add(SLOT_VOLUME_PIANO, dbToLinearGain(piano.volumeDb))
        add(SLOT_TRANSPOSE_PIANO, piano.transpose.toFloat())
        add(SLOT_KEY_LOW_PIANO, piano.keyRangeLow.toFloat())
        add(SLOT_KEY_HIGH_PIANO, piano.keyRangeHigh.toFloat())

        // Organ slot uses the dedicated setBfree parameter block.
        val organ = performance.organ
        add(ORGAN_ENABLE, boolValue(organ.enabled))
        add(ORGAN_VOLUME_DB, organ.volumeDb)
        add(ORGAN_TRANSPOSE, organ.transpose.toFloat())
        add(ORGAN_KEY_LOW, organ.keyRangeLow.toFloat())
        add(ORGAN_KEY_HIGH, organ.keyRangeHigh.toFloat())
        organ.drawbars.forEachIndexed { index, level ->
            add(ORGAN_DRAWBAR_BASE + index.toUInt(), level.toFloat())
        }
        add(ORGAN_PERCUSSION, boolValue(organ.percussionEnabled))
        add(ORGAN_LESLIE_SPEED, leslieSpeedValue(organ.leslieSpeed))

        // Synth slot uses the dedicated subtractive synth parameter block.
        val synth = performance.synth
        add(SYNTH_ENABLE, boolValue(synth.enabled))
        add(SYNTH_VOLUME_DB, synth.volumeDb)
        add(SYNTH_TRANSPOSE, synth.transpose.toFloat())
        add(SYNTH_KEY_LOW, synth.keyRangeLow.toFloat())
        add(SYNTH_KEY_HIGH, synth.keyRangeHigh.toFloat())
        add(SYNTH_WAVEFORM, waveformValue(synth.waveform))
        add(SYNTH_CUTOFF_HZ, synth.cutoffHz)
        add(SYNTH_RESONANCE, synth.resonance)
        add(SYNTH_ATTACK_MS, synth.attackMs)
        add(SYNTH_RELEASE_MS, synth.releaseMs)
        add(SYNTH_OSC2_WAVEFORM, waveformValue(synth.osc2Waveform))
        add(SYNTH_OSC2_MIX, synth.osc2Mix)
        add(SYNTH_OSC2_SEMITONES, synth.osc2Semitones)
        add(SYNTH_UNISON_VOICES, synth.unisonVoices.toFloat())
        add(SYNTH_UNISON_DETUNE, synth.unisonDetune)
        add(SYNTH_FILTER_ENV_AMOUNT, synth.filterEnvAmount)
        add(SYNTH_FILTER_ENV_ATTACK_MS, synth.filterEnvAttackMs)
        add(SYNTH_FILTER_ENV_DECAY_MS, synth.filterEnvDecayMs)
        add(SYNTH_FILTER_ENV_SUSTAIN, synth.filterEnvSustain)
        add(SYNTH_FILTER_ENV_RELEASE_MS, synth.filterEnvReleaseMs)
        add(SYNTH_DRIVE, synth.drive)
        add(SYNTH_VELOCITY_SENS, synth.velocitySensitivity)
        add(SYNTH_LFO_RATE_HZ, synth.lfoRateHz)
        add(SYNTH_LFO_PITCH_SEMITONES, synth.lfoPitchSemitones)
        add(SYNTH_LFO_CUTOFF_DEPTH, synth.lfoCutoffDepth)

        // Global FX rack.
        val fx = performance.fx
        add(FX_ENABLE, boolValue(fx.enabled))
        add(FX_EQ_ENABLE, boolValue(fx.eq.enabled))
        add(FX_EQ_LOW_DB, fx.eq.lowDb)
        add(FX_EQ_MID_DB, fx.eq.midDb)
        add(FX_EQ_HIGH_DB, fx.eq.highDb)
        add(FX_DRIVE_ENABLE, boolValue(fx.drive.enabled))
        add(FX_DRIVE, fx.drive.drive)
        add(FX_DRIVE_MIX, fx.drive.mix)
        add(FX_MOD_ENABLE, boolValue(fx.mod.enabled))
        add(FX_MOD_TYPE, fxModTypeValue(fx.mod.type))
        add(FX_MOD_RATE_HZ, fx.mod.rateHz)
        add(FX_MOD_DEPTH, fx.mod.depth)
        add(FX_MOD_MIX, fx.mod.mix)
        add(FX_DELAY_ENABLE, boolValue(fx.delay.enabled))
        add(FX_DELAY_TIME_MS, fx.delay.timeMs)
        add(FX_DELAY_FEEDBACK, fx.delay.feedback)
        add(FX_DELAY_MIX, fx.delay.mix)
        add(FX_REVERB_ENABLE, boolValue(fx.reverb.enabled))
        add(FX_REVERB_ROOM_SIZE, fx.reverb.roomSize)
        add(FX_REVERB_DECAY, fx.reverb.decay)
        add(FX_REVERB_MIX, fx.reverb.mix)

        return calls
    }
}
