// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.model

import kotlin.math.abs
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertFalse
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

    @Test
    fun applyCoversDrawbarsCutoffAndFxBypassTargets() {
        val base = Performance(
            synth = Performance().synth.copy(cutoffHz = 8_000.0f),
            fx = Performance().fx.copy(enabled = true),
            midiCc = MidiCcMap(
                bindings = listOf(
                    MidiCcBinding(20, MidiCcTarget.ORGAN_DRAWBAR_3),
                    MidiCcBinding(21, MidiCcTarget.ORGAN_DRAWBAR_8),
                    MidiCcBinding(22, MidiCcTarget.SYNTH_CUTOFF_HZ, 100.0f, 4_000.0f),
                    MidiCcBinding(23, MidiCcTarget.FX_ENABLE),
                    MidiCcBinding(24, MidiCcTarget.FX_DELAY_ENABLE),
                ),
            ),
        )
        val result = MidiCcMapper.applyAll(
            base,
            listOf(20 to 127, 21 to 48, 22 to 127, 23 to 0, 24 to 127),
        )
        assertEquals(8, result.organ.drawbars[3])
        assertEquals(3, result.organ.drawbars[8])
        assertEquals(4_000.0f, result.synth.cutoffHz)
        assertFalse(result.fx.enabled)
        assertTrue(result.fx.delay.enabled)
        assertTrue(PerformanceValidator.isValid(result))
    }

    @Test
    fun mapMaintainsOneToOneBindingsAndRejectsExcessBindings() {
        val map = MidiCcMap()
            .withBinding(MidiCcBinding(7, MidiCcTarget.MASTER_GAIN_DB))
            .withBinding(MidiCcBinding(74, MidiCcTarget.SYNTH_CUTOFF_HZ))
        assertEquals(2, map.bindings.size)

        val replaced = map.withBinding(
            MidiCcBinding(7, MidiCcTarget.ORGAN_DRAWBAR_0, 0.0f, 8.0f),
        )
        assertEquals(2, replaced.bindings.size)
        assertEquals(MidiCcTarget.ORGAN_DRAWBAR_0, replaced.bindingFor(7)?.target)
        assertFailsWith<IllegalArgumentException> {
            replaced.withBinding(MidiCcBinding(200, MidiCcTarget.FX_ENABLE))
        }
        assertFailsWith<IllegalArgumentException> {
            replaced.withBinding(MidiCcBinding(8, MidiCcTarget.FX_DRIVE, 2.0f, 1.0f))
        }

        val tooMany = MidiCcMap(
            (0..MidiCcValidator.MAX_BINDINGS).map { controller ->
                MidiCcBinding(
                    controller = controller % 128,
                    target = MidiCcTarget.entries[controller / 128 % MidiCcTarget.entries.size],
                )
            },
        )
        assertTrue(
            MidiCcValidator.validate(tooMany).any { it.path.endsWith("bindings") },
        )
    }

    @Test
    fun duplicateTargetsAndNonFiniteRangesAreRejected() {
        val duplicateTarget = MidiCcMap(
            listOf(
                MidiCcBinding(1, MidiCcTarget.SYNTH_CUTOFF_HZ),
                MidiCcBinding(2, MidiCcTarget.SYNTH_CUTOFF_HZ),
            ),
        )
        assertTrue(
            MidiCcValidator.validate(duplicateTarget).any {
                it.message.contains("synth.cutoffHz") && it.message.contains("more than once")
            },
        )
        assertTrue(
            MidiCcValidator.validate(
                MidiCcBinding(1, MidiCcTarget.SYNTH_CUTOFF_HZ, Float.NaN, 1000.0f),
            ).any { it.path.endsWith("range") },
        )
    }

    @Test
    fun feedbackGuardIgnoresMatchingEchoOnly() {
        val performance = Performance(
            midiCc = MidiCcMap(
                listOf(MidiCcBinding(74, MidiCcTarget.SYNTH_CUTOFF_HZ)),
            ),
        )
        val guard = MidiCcFeedbackGuard()
        guard.markOutbound(74, 64)
        assertFailsWith<IllegalArgumentException> { guard.markOutbound(128, 1) }
        assertFailsWith<IllegalArgumentException> { guard.consumeInbound(74, 128) }

        // The matching echo is consumed and leaves the performance unchanged.
        assertEquals(performance, guard.apply(performance, 74, 64))
        // A later real move is applied normally.
        val moved = guard.apply(performance, 74, 127)
        assertEquals(20_000.0f, moved.synth.cutoffHz)
        assertTrue(MidiCcMapper.apply(performance, 74, 0).synth.cutoffHz < 21.0f)
    }
}
