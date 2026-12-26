// SPDX-License-Identifier: GPL-3.0-or-later
@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package audio.openstage.shared.native

import audio.openstage.shared.cinterop.STAGE_ERROR_INVALID_ARGUMENT
import audio.openstage.shared.cinterop.STAGE_PARAM_MASTER_GAIN
import audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_VOLUME_DB
import audio.openstage.shared.cinterop.STAGE_PARAM_SLOT_VOLUME_PIANO
import audio.openstage.shared.model.DelaySettings
import audio.openstage.shared.model.DriveSettings
import audio.openstage.shared.model.EqSettings
import audio.openstage.shared.model.FxModType
import audio.openstage.shared.model.FxSettings
import audio.openstage.shared.model.LeslieSpeed
import audio.openstage.shared.model.ModSettings
import audio.openstage.shared.model.OrganSlot
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PerformanceValidationException
import audio.openstage.shared.model.PianoSlot
import audio.openstage.shared.model.ReverbSettings
import audio.openstage.shared.model.SynthSlot
import audio.openstage.shared.model.SynthWaveform
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class NativeBridgeTest {
    private fun stagePerformance() = Performance(
        name = "Native Integration",
        masterGainDb = -6.0f,
        piano = PianoSlot(
            enabled = true,
            volumeDb = -3.0f,
            transpose = 0,
            keyRangeLow = 21,
            keyRangeHigh = 72,
        ),
        organ = OrganSlot(
            enabled = true,
            volumeDb = -8.0f,
            transpose = 0,
            keyRangeLow = 0,
            keyRangeHigh = 127,
            drawbars = listOf(8, 8, 6, 4, 0, 0, 0, 0, 0),
            percussionEnabled = true,
            leslieSpeed = LeslieSpeed.FAST,
        ),
        synth = SynthSlot(
            enabled = true,
            volumeDb = -10.0f,
            transpose = 0,
            keyRangeLow = 0,
            keyRangeHigh = 127,
            waveform = SynthWaveform.SAW,
            cutoffHz = 1800.0f,
            resonance = 0.35f,
            attackMs = 8.0f,
            releaseMs = 180.0f,
            osc2Waveform = SynthWaveform.PULSE,
            osc2Mix = 0.4f,
            osc2Semitones = -7.0f,
            unisonVoices = 3,
            unisonDetune = 0.5f,
            filterEnvAmount = 0.6f,
            filterEnvAttackMs = 10.0f,
            filterEnvDecayMs = 250.0f,
            filterEnvSustain = 0.4f,
            filterEnvReleaseMs = 180.0f,
            drive = 0.25f,
            velocitySensitivity = 0.8f,
            lfoRateHz = 5.5f,
            lfoPitchSemitones = 1.2f,
            lfoCutoffDepth = 0.3f,
        ),
        fx = FxSettings(
            enabled = true,
            eq = EqSettings(enabled = true, lowDb = 2.0f, midDb = -1.0f, highDb = 1.5f),
            drive = DriveSettings(enabled = true, drive = 0.3f, mix = 0.5f),
            mod = ModSettings(
                enabled = true,
                type = FxModType.CHORUS,
                rateHz = 0.8f,
                depth = 0.4f,
                mix = 0.35f,
            ),
            delay = DelaySettings(enabled = true, timeMs = 250.0f, feedback = 0.25f, mix = 0.2f),
            reverb = ReverbSettings(enabled = true, roomSize = 0.6f, decay = 0.4f, mix = 0.15f),
        ),
    )

    @Test
    fun engineCanBeCreatedConfiguredRenderedAndDestroyed() {
        val engine = NativeStageEngine.create(48_000.0, 256)
        try {
            val sent = StageDspBridge.apply(engine, stagePerformance())
            assertTrue(sent >= 50, "expected all bridge parameters to be sent, got $sent")

            engine.reset()
            assertTrue(engine.pushMidi(0, byteArrayOf(0x90.toByte(), 60, 100)))
            val left = FloatArray(256)
            val right = FloatArray(256)
            engine.process(left, right)
            assertTrue(left.all { it.isFinite() } && right.all { it.isFinite() })
            val energy = left.sumOf { (it * it).toDouble() } + right.sumOf { (it * it).toDouble() }
            assertTrue(energy > 1.0e-6, "expected audible output after note-on, energy=$energy")

            assertTrue(engine.pushMidi(0, byteArrayOf(0x80.toByte(), 60, 0)))
            engine.process(left, right)
            assertTrue(left.all { it.isFinite() } && right.all { it.isFinite() })
        } finally {
            engine.close()
            engine.close() // idempotent
        }
        assertTrue(engine.isClosed)
        assertFailsWith<IllegalStateException> {
            engine.setParam(STAGE_PARAM_MASTER_GAIN, 0.5f)
        }
    }

    @Test
    fun bridgeRejectsInvalidPerformanceBeforeTouchingEngine() {
        val invalid = Performance(
            piano = PianoSlot(keyRangeLow = 100, keyRangeHigh = 10),
        )
        val engine = NativeStageEngine.create(48_000.0, 128)
        try {
            assertFailsWith<PerformanceValidationException> {
                StageDspBridge.apply(engine, invalid)
            }
            // Engine must still be healthy after the failed bridge call.
            assertTrue(engine.setParam(STAGE_PARAM_MASTER_GAIN, 0.8f))
            val left = FloatArray(128)
            val right = FloatArray(128)
            engine.process(left, right)
        } finally {
            engine.close()
        }
    }

    @Test
    fun nativeAbiRejectsUnknownParamNonFiniteAndInvalidSfzPath() {
        val engine = NativeStageEngine.create(44_100.0, 64)
        try {
            assertFalse(engine.setParam(9999u, 0.5f))
            assertFalse(engine.setParam(STAGE_PARAM_MASTER_GAIN, Float.NaN))
            assertFalse(engine.setParam(STAGE_PARAM_MASTER_GAIN, Float.POSITIVE_INFINITY))
            assertTrue(engine.setParam(STAGE_PARAM_MASTER_GAIN, 0.5f))

            val invalidSfz = engine.loadSfz("")
            assertEquals(STAGE_ERROR_INVALID_ARGUMENT, invalidSfz)
            assertFalse(StageDspBridge.isOk(invalidSfz))
            assertNull(StageDspBridge.loadPianoSfz(engine, Performance()))
        } finally {
            engine.close()
        }
    }

    @Test
    fun parameterMappingMatchesDocumentedRanges() {
        val performance = stagePerformance()
        val calls = StageDspBridge.parameterCalls(performance).toMap()
        val master = calls.getValue(STAGE_PARAM_MASTER_GAIN)
        assertTrue(kotlin.math.abs(master - 0.5011872f) < 1.0e-4f)
        val pianoVolume = calls.getValue(STAGE_PARAM_SLOT_VOLUME_PIANO)
        assertTrue(kotlin.math.abs(pianoVolume - 0.70794576f) < 1.0e-4f)
        assertEquals(-8.0f, calls.getValue(STAGE_PARAM_ORGAN_VOLUME_DB))
        assertEquals(1.0f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_PERCUSSION))
        assertEquals(1.0f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_ORGAN_LESLIE_SPEED))
        assertEquals(1800.0f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_CUTOFF_HZ))
        assertEquals(
            4.0f,
            calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_OSC2_WAVEFORM),
        )
        assertEquals(0.4f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_OSC2_MIX))
        assertEquals(-7.0f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_OSC2_SEMITONES))
        assertEquals(3.0f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_UNISON_VOICES))
        assertEquals(0.5f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_UNISON_DETUNE))
        assertEquals(0.6f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_FILTER_ENV_AMOUNT))
        assertEquals(10.0f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_FILTER_ENV_ATTACK_MS))
        assertEquals(250.0f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_FILTER_ENV_DECAY_MS))
        assertEquals(0.4f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_FILTER_ENV_SUSTAIN))
        assertEquals(180.0f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_FILTER_ENV_RELEASE_MS))
        assertEquals(0.25f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_DRIVE))
        assertEquals(0.8f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_VELOCITY_SENS))
        assertEquals(5.5f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_LFO_RATE_HZ))
        assertEquals(1.2f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_LFO_PITCH_SEMITONES))
        assertEquals(0.3f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_SYNTH_LFO_CUTOFF_DEPTH))
        assertEquals(0.25f, calls.getValue(audio.openstage.shared.cinterop.STAGE_PARAM_FX_DELAY_FEEDBACK))
    }

    @Test
    fun repeatedEngineLifecycleDoesNotLeakOrCorruptState() {
        repeat(256) { index ->
            val engine = NativeStageEngine.create(48_000.0, 64)
            try {
                assertTrue(engine.setParam(STAGE_PARAM_MASTER_GAIN, (index % 10) / 10.0f))
                engine.reset()
                val left = FloatArray(64)
                val right = FloatArray(64)
                engine.process(left, right)
            } finally {
                engine.close()
            }
        }
    }
}
