// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.model

import kotlin.math.abs
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertTrue

class MidiCcTest {
    @Test
    fun normalizeAcceptsOnlySevenBitValues() {
        assertEquals(0.0f, MidiCcMapper.normalize(0))
        assertEquals(1.0f, MidiCcMapper.normalize(127))
        assertFailsWith<IllegalArgumentException> { MidiCcMapper.normalize(-1) }
        assertFailsWith<IllegalArgumentException> { MidiCcMapper.normalize(128) }
    }

    @Test
    fun mapValueInterpolatesBindingRange() {
        val binding = MidiCcBinding(
            controller = 7,
            target = MidiCcTarget.MASTER_GAIN_DB,
            minValue = -60.0f,
            maxValue = 12.0f,
        )
        assertEquals(-60.0f, MidiCcMapper.mapValue(binding, 0))
        assertEquals(12.0f, MidiCcMapper.mapValue(binding, 127))
        val middle = MidiCcMapper.mapValue(binding, 64)
        val expected = -60.0f + 72.0f * (64.0f / 127.0f)
        assertTrue(abs(middle - expected) < 1.0e-4f)
    }

    @Test
    fun applyUpdatesEverySupportedTarget() {
        val base = Performance(
            midiCc = MidiCcMap(
                bindings = listOf(
                    MidiCcBinding(7, MidiCcTarget.MASTER_GAIN_DB, -60.0f, 0.0f),
                    MidiCcBinding(8, MidiCcTarget.PIANO_VOLUME_DB, -60.0f, 0.0f),
                    MidiCcBinding(9, MidiCcTarget.ORGAN_VOLUME_DB, -60.0f, 0.0f),
                    MidiCcBinding(10, MidiCcTarget.SYNTH_VOLUME_DB, -60.0f, 0.0f),
                    MidiCcBinding(11, MidiCcTarget.FX_DRIVE, 0.0f, 1.0f),
                    MidiCcBinding(12, MidiCcTarget.FX_DELAY_MIX, 0.0f, 1.0f),
                    MidiCcBinding(13, MidiCcTarget.FX_REVERB_MIX, 0.0f, 1.0f),
                    MidiCcBinding(14, MidiCcTarget.FX_MOD_RATE_HZ, 0.5f, 8.0f),
                ),
            ),
        )
        val result = MidiCcMapper.applyAll(
            base,
            listOf(
                7 to 127,
                8 to 0,
                9 to 64,
                10 to 127,
                11 to 127,
                12 to 0,
                13 to 127,
                14 to 0,
            ),
        )
        assertEquals(0.0f, result.masterGainDb)
        assertEquals(-60.0f, result.piano.volumeDb)
        assertTrue(abs(result.organ.volumeDb - (-60.0f + 60.0f * 64.0f / 127.0f)) < 1.0e-4f)
        assertEquals(0.0f, result.synth.volumeDb)
        assertEquals(1.0f, result.fx.drive.drive)
        assertEquals(0.0f, result.fx.delay.mix)
        assertEquals(1.0f, result.fx.reverb.mix)
        assertEquals(0.5f, result.fx.mod.rateHz)
    }

    @Test
    fun unboundOrDisabledBindingsLeavePerformanceUnchanged() {
        val base = Performance(
            midiCc = MidiCcMap(
                bindings = listOf(
                    MidiCcBinding(7, MidiCcTarget.MASTER_GAIN_DB, -60.0f, 0.0f, enabled = false),
                ),
            ),
        )
        assertEquals(base, MidiCcMapper.apply(base, 7, 127))
        assertEquals(base, MidiCcMapper.apply(base, 10, 127))
        assertFailsWith<IllegalArgumentException> { MidiCcMapper.apply(base, 128, 1) }
    }

    @Test
    fun bindingValidationCatchesInvalidMappings() {
        val invalidController = MidiCcBinding(128, MidiCcTarget.MASTER_GAIN_DB)
        assertTrue(MidiCcValidator.validate(invalidController).any { it.path.endsWith("controller") })

        val inverted = MidiCcBinding(7, MidiCcTarget.MASTER_GAIN_DB, 0.0f, -60.0f)
        assertTrue(MidiCcValidator.validate(inverted).any { it.path.endsWith("range") })

        val outsideTarget = MidiCcBinding(7, MidiCcTarget.FX_DRIVE, -1.0f, 2.0f)
        val rangePaths = MidiCcValidator.validate(outsideTarget).map { it.path }
        assertTrue(rangePaths.any { it.endsWith("minValue") })
        assertTrue(rangePaths.any { it.endsWith("maxValue") })

        val duplicate = MidiCcMap(
            listOf(
                MidiCcBinding(7, MidiCcTarget.MASTER_GAIN_DB),
                MidiCcBinding(7, MidiCcTarget.PIANO_VOLUME_DB),
            ),
        )
        assertTrue(MidiCcValidator.validate(duplicate).any { it.message.contains("more than once") })

        val performance = Performance(
            midiCc = MidiCcMap(listOf(MidiCcBinding(200, MidiCcTarget.FX_DRIVE))),
        )
        assertTrue(performance.validate().any { it.path.startsWith("midiCc.bindings[0]") })
    }

    @Test
    fun roundToCcClampsAndRounds() {
        assertEquals(0, MidiCcMapper.roundToCc(-10.0f, 0.0f, 1.0f))
        assertEquals(127, MidiCcMapper.roundToCc(10.0f, 0.0f, 1.0f))
        assertEquals(64, MidiCcMapper.roundToCc(0.5f, 0.0f, 1.0f))
        assertFailsWith<IllegalArgumentException> {
            MidiCcMapper.roundToCc(Float.NaN, 0.0f, 1.0f)
        }
    }
}
