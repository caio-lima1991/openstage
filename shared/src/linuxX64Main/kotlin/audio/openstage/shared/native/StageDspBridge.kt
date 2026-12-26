// SPDX-License-Identifier: GPL-3.0-or-later
@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package audio.openstage.shared.native

import audio.openstage.shared.cinterop.STAGE_FX_MOD_CHORUS
import audio.openstage.shared.cinterop.STAGE_LESLIE_SPEED_FAST
import audio.openstage.shared.cinterop.STAGE_OK
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_CHORUS_MIX
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_DELAY_ENABLE
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_DELAY_FEEDBACK
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_DELAY_MIX
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_DELAY_TIME_MS
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_DRIVE
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_DRIVE_ENABLE
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_DRIVE_MIX
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_ENABLE
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_EQ_ENABLE
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_EQ_HIGH_DB
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_EQ_LOW_DB
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_EQ_MID_DB
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_MOD_DEPTH
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_MOD_ENABLE
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_MOD_RATE_HZ
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_MOD_TYPE
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_REVERB_DECAY
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_REVERB_ENABLE
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_REVERB_MIX
import audio.openstage.shared.cinterop.STAGE_PARAM_FX_REVERB_ROOM_SIZE
import audio.openstage.shared.cinterop.STAGE_PARAM_MASTER_GAIN
import audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_DRAWBAR_BASE
import audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_ENABLE
import audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_KEY_HIGH
import audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_KEY_LOW
import audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_LESLIE_SPEED
import audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_PERCUSSION
import audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_TRANSPOSE
import audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_VOLUME_DB
import audio.openstage.shared.cinterop.STAGE_PARAM_SLOT_ENABLE_PIANO
import audio.openstage.shared.cinterop.STAGE_PARAM_SLOT_KEY_HIGH_PIANO
import audio.openstage.shared.cinterop.STAGE_PARAM_SLOT_KEY_LOW_PIANO
import audio.openstage.shared.cinterop.STAGE_PARAM_SLOT_TRANSPOSE_PIANO
import audio.openstage.shared.cinterop.STAGE_PARAM_SLOT_VOLUME_PIANO
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_ATTACK_MS
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_CUTOFF_HZ
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_ENABLE
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_KEY_HIGH
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_KEY_LOW
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_RELEASE_MS
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_RESONANCE
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_TRANSPOSE
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_VOLUME_DB
import audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_WAVEFORM
import audio.openstage.shared.model.FxModType
import audio.openstage.shared.model.LeslieSpeed
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PerformanceValidator
import audio.openstage.shared.model.SynthWaveform
import kotlin.math.pow

/** Maps domain enums/values to the C ABI and applies a [Performance]. */
object StageDspBridge {
    fun dbToLinearGain(db: Float): Float {
        if (!db.isFinite()) return 0.0f
        if (db <= -120.0f) return 0.0f
        return 10.0.pow(db / 20.0).toFloat().coerceIn(0.0f, 4.0f)
    }

    fun boolValue(enabled: Boolean): Float = if (enabled) 1.0f else 0.0f

    fun leslieSpeedValue(speed: LeslieSpeed): Float = when (speed) {
        LeslieSpeed.SLOW -> 0.0f
        LeslieSpeed.FAST -> STAGE_LESLIE_SPEED_FAST.toFloat()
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
        FxModType.CHORUS -> STAGE_FX_MOD_CHORUS.toFloat()
        FxModType.TREMOLO -> 1.0f
        FxModType.PHASER -> 2.0f
    }

    /** Produces the complete ordered list of stage_set_param calls for [performance]. */
    fun parameterCalls(performance: Performance): List<Pair<UInt, Float>> =
        StageParamMapper.parameterCalls(performance)

    /**
     * Validates [performance] and enqueues every configuration call through
     * stage_set_param. Returns the number of parameters sent.
     */
    fun apply(engine: NativeStageEngine, performance: Performance): Int {
        val calls = parameterCalls(performance)
        for ((paramId, value) in calls) {
            if (!engine.setParam(paramId, value)) {
                throw IllegalStateException(
                    "stage_set_param failed for param id $paramId value $value",
                )
            }
        }
        return calls.size
    }

    /**
     * Loads the piano SFZ path from [performance] if present. Returns null when
     * no path is configured, otherwise the StageStatus value from stage_load_sfz.
     */
    fun loadPianoSfz(engine: NativeStageEngine, performance: Performance): Int? {
        PerformanceValidator.requireValid(performance)
        val path = performance.piano.sfzPath ?: return null
        return engine.loadSfz(path)
    }

    fun isOk(status: Int): Boolean = status == STAGE_OK
}
