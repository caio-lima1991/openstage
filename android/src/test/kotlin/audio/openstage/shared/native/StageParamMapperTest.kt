// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.native

import audio.openstage.shared.model.FxModType
import audio.openstage.shared.model.LeslieSpeed
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.SynthWaveform
import audio.openstage.android.model.BuiltInPresets
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class StageParamMapperTest {
    @Test
    fun mapsFullPerformanceToDocumentedStageParamIds() {
        val performance = Performance(
            masterGainDb = 0.0f,
            piano = Performance().piano.copy(volumeDb = -6.0f, transpose = 3),
            organ = Performance().organ.copy(
                enabled = true,
                volumeDb = -4.0f,
                percussionEnabled = true,
                leslieSpeed = LeslieSpeed.FAST,
            ),
            synth = Performance().synth.copy(
                enabled = true,
                waveform = SynthWaveform.SQUARE,
                cutoffHz = 1200.0f,
                osc2Waveform = SynthWaveform.PULSE,
                osc2Mix = 0.35f,
                osc2Semitones = 5.0f,
                unisonVoices = 4,
                unisonDetune = 0.7f,
                filterEnvAmount = 0.5f,
                filterEnvAttackMs = 20.0f,
                filterEnvDecayMs = 400.0f,
                filterEnvSustain = 0.25f,
                filterEnvReleaseMs = 220.0f,
                drive = 0.6f,
                velocitySensitivity = 0.9f,
                lfoRateHz = 6.0f,
                lfoPitchSemitones = 2.0f,
                lfoCutoffDepth = 0.4f,
            ),
            fx = Performance().fx.copy(
                enabled = true,
                mod = Performance().fx.mod.copy(type = FxModType.PHASER, mix = 0.3f),
            ),
        )

        val calls = StageParamMapper.parameterCalls(performance).toMap()

        assertEquals(1.0f, calls.getValue(StageParamMapper.MASTER_GAIN))
        assertEquals(StageParamMapper.dbToLinearGain(-6.0f), calls.getValue(StageParamMapper.SLOT_VOLUME_PIANO))
        assertEquals(3.0f, calls.getValue(StageParamMapper.SLOT_TRANSPOSE_PIANO))
        assertEquals(1.0f, calls.getValue(StageParamMapper.ORGAN_ENABLE))
        assertEquals(-4.0f, calls.getValue(StageParamMapper.ORGAN_VOLUME_DB))
        assertEquals(1.0f, calls.getValue(StageParamMapper.ORGAN_PERCUSSION))
        assertEquals(1.0f, calls.getValue(StageParamMapper.ORGAN_LESLIE_SPEED))
        assertEquals(2.0f, calls.getValue(StageParamMapper.SYNTH_WAVEFORM))
        assertEquals(1200.0f, calls.getValue(StageParamMapper.SYNTH_CUTOFF_HZ))
        assertEquals(4.0f, calls.getValue(StageParamMapper.SYNTH_OSC2_WAVEFORM))
        assertEquals(0.35f, calls.getValue(StageParamMapper.SYNTH_OSC2_MIX))
        assertEquals(5.0f, calls.getValue(StageParamMapper.SYNTH_OSC2_SEMITONES))
        assertEquals(4.0f, calls.getValue(StageParamMapper.SYNTH_UNISON_VOICES))
        assertEquals(0.7f, calls.getValue(StageParamMapper.SYNTH_UNISON_DETUNE))
        assertEquals(0.5f, calls.getValue(StageParamMapper.SYNTH_FILTER_ENV_AMOUNT))
        assertEquals(20.0f, calls.getValue(StageParamMapper.SYNTH_FILTER_ENV_ATTACK_MS))
        assertEquals(400.0f, calls.getValue(StageParamMapper.SYNTH_FILTER_ENV_DECAY_MS))
        assertEquals(0.25f, calls.getValue(StageParamMapper.SYNTH_FILTER_ENV_SUSTAIN))
        assertEquals(220.0f, calls.getValue(StageParamMapper.SYNTH_FILTER_ENV_RELEASE_MS))
        assertEquals(0.6f, calls.getValue(StageParamMapper.SYNTH_DRIVE))
        assertEquals(0.9f, calls.getValue(StageParamMapper.SYNTH_VELOCITY_SENS))
        assertEquals(6.0f, calls.getValue(StageParamMapper.SYNTH_LFO_RATE_HZ))
        assertEquals(2.0f, calls.getValue(StageParamMapper.SYNTH_LFO_PITCH_SEMITONES))
        assertEquals(0.4f, calls.getValue(StageParamMapper.SYNTH_LFO_CUTOFF_DEPTH))
        assertEquals(2.0f, calls.getValue(StageParamMapper.FX_MOD_TYPE))
        assertEquals(0.3f, calls.getValue(StageParamMapper.FX_MOD_MIX))
        assertEquals(1.0f, calls.getValue(StageParamMapper.FX_ENABLE))
    }

    @Test
    fun builtInPackCoversFullLayerAndSplitPresets() {
        val presets = BuiltInPresets.presets()
        assertEquals(
            listOf(
                BuiltInPresets.FULL,
                BuiltInPresets.LAYER_PIANO_PAD,
                BuiltInPresets.SPLIT_ORGAN_PIANO,
            ),
            presets.map { it.name },
        )
        assertTrue(presets.all { it.validate().isEmpty() })
        val split = presets.first { it.name == BuiltInPresets.SPLIT_ORGAN_PIANO }
        assertEquals(59, split.performance.piano.keyRangeHigh)
        assertEquals(60, split.performance.organ.keyRangeLow)
    }
}
