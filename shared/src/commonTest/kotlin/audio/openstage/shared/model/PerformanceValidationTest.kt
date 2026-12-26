// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.model

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class PerformanceValidationTest {
    @Test
    fun defaultPerformanceIsValid() {
        assertTrue(PerformanceValidator.validate(Performance()).isEmpty())
        assertTrue(PerformanceValidator.isValid(Performance()))
        PerformanceValidator.requireValid(Performance())
    }

    @Test
    fun keyRangesMustBeMidiAndOrdered() {
        val lowOut = Performance(piano = PianoSlot(keyRangeLow = -1))
        assertTrue(lowOut.validate().any { it.path == "piano.keyRangeLow" })

        val highOut = Performance(synth = SynthSlot(keyRangeHigh = 128))
        assertTrue(highOut.validate().any { it.path == "synth.keyRangeHigh" })

        val inverted = Performance(organ = OrganSlot(keyRangeLow = 80, keyRangeHigh = 40))
        val errors = inverted.validate()
        assertTrue(errors.any { it.path == "organ.keyRange" })
        assertTrue(errors.any { it.message.contains("keyRangeLow 80") })
    }

    @Test
    fun transposeAndVolumesRespectLimits() {
        val transpose = Performance(
            piano = PianoSlot(transpose = -25),
            organ = OrganSlot(transpose = 25),
        )
        val transposeErrors = transpose.validate()
        assertTrue(transposeErrors.any { it.path == "piano.transpose" })
        assertTrue(transposeErrors.any { it.path == "organ.transpose" })

        val volumes = Performance(
            masterGainDb = 13.0f,
            piano = PianoSlot(volumeDb = -121.0f),
            synth = SynthSlot(volumeDb = Float.NaN),
        )
        val volumeErrors = volumes.validate()
        assertTrue(volumeErrors.any { it.path == "masterGainDb" })
        assertTrue(volumeErrors.any { it.path == "piano.volumeDb" })
        assertTrue(volumeErrors.any { it.path == "synth.volumeDb" })
    }

    @Test
    fun organDrawbarsAndSpecificParamsAreValidated() {
        val wrongCount = Performance(organ = OrganSlot(drawbars = listOf(8, 8, 6)))
        assertTrue(wrongCount.validate().any { it.path == "organ.drawbars" })

        val wrongLevel = Performance(
            organ = OrganSlot(drawbars = listOf(8, 8, 6, 0, 0, 0, 0, 0, 9)),
        )
        assertTrue(wrongLevel.validate().any { it.path == "organ.drawbars[8]" })
    }

    @Test
    fun synthParamsAreValidated() {
        val invalid = Performance(
            synth = SynthSlot(
                cutoffHz = 19.0f,
                resonance = 1.1f,
                attackMs = -1.0f,
                releaseMs = 5001.0f,
            ),
        )
        val paths = invalid.validate().map { it.path }.toSet()
        assertTrue("synth.cutoffHz" in paths)
        assertTrue("synth.resonance" in paths)
        assertTrue("synth.attackMs" in paths)
        assertTrue("synth.releaseMs" in paths)

        val maxInclusive = Performance(
            synth = SynthSlot(
                cutoffHz = 20000.0f,
                resonance = 1.0f,
                attackMs = 0.0f,
                releaseMs = 5000.0f,
            ),
        )
        assertTrue(maxInclusive.validate().isEmpty())
    }

    @Test
    fun synthAdvancedParamsAreValidated() {
        val invalid = Performance(
            synth = SynthSlot(
                osc2Mix = 1.1f,
                osc2Semitones = -25.0f,
                unisonVoices = 5,
                unisonDetune = -0.1f,
                filterEnvAmount = 1.1f,
                filterEnvAttackMs = 5001.0f,
                filterEnvDecayMs = -1.0f,
                filterEnvSustain = 1.1f,
                filterEnvReleaseMs = 5001.0f,
                drive = 1.1f,
                velocitySensitivity = -0.1f,
                lfoRateHz = 20.1f,
                lfoPitchSemitones = 12.1f,
                lfoCutoffDepth = 1.1f,
            ),
        )
        val paths = invalid.validate().map { it.path }.toSet()
        listOf(
            "synth.osc2Mix",
            "synth.osc2Semitones",
            "synth.unisonVoices",
            "synth.unisonDetune",
            "synth.filterEnvAmount",
            "synth.filterEnvAttackMs",
            "synth.filterEnvDecayMs",
            "synth.filterEnvSustain",
            "synth.filterEnvReleaseMs",
            "synth.drive",
            "synth.velocitySensitivity",
            "synth.lfoRateHz",
            "synth.lfoPitchSemitones",
            "synth.lfoCutoffDepth",
        ).forEach { assertTrue(it in paths, "missing validation path $it") }

        val valid = Performance(
            synth = SynthSlot(
                osc2Mix = 1.0f,
                osc2Semitones = -24.0f,
                unisonVoices = 4,
                unisonDetune = 1.0f,
                filterEnvAmount = 1.0f,
                filterEnvAttackMs = 5000.0f,
                filterEnvDecayMs = 0.0f,
                filterEnvSustain = 1.0f,
                filterEnvReleaseMs = 5000.0f,
                drive = 1.0f,
                velocitySensitivity = 1.0f,
                lfoRateHz = 20.0f,
                lfoPitchSemitones = 12.0f,
                lfoCutoffDepth = 1.0f,
            ),
        )
        assertTrue(valid.validate().isEmpty())
    }

    @Test
    fun fxParamsAreValidated() {
        val invalid = Performance(
            fx = FxSettings(
                eq = EqSettings(lowDb = -18.1f, midDb = 18.1f, highDb = Float.NaN),
                drive = DriveSettings(drive = -0.1f, mix = 1.1f),
                mod = ModSettings(rateHz = 0.04f, depth = 2.0f, mix = -0.2f),
                delay = DelaySettings(timeMs = 0.5f, feedback = 0.96f, mix = 1.01f),
                reverb = ReverbSettings(roomSize = -0.01f, decay = 1.2f, mix = -1.0f),
            ),
        )
        val paths = invalid.validate().map { it.path }.toSet()
        listOf(
            "fx.eq.lowDb",
            "fx.eq.midDb",
            "fx.eq.highDb",
            "fx.drive.drive",
            "fx.drive.mix",
            "fx.mod.rateHz",
            "fx.mod.depth",
            "fx.mod.mix",
            "fx.delay.timeMs",
            "fx.delay.feedback",
            "fx.delay.mix",
            "fx.reverb.roomSize",
            "fx.reverb.decay",
            "fx.reverb.mix",
        ).forEach { path -> assertTrue(path in paths, "expected violation at $path, got $paths") }
    }

    @Test
    fun metadataAndSchemaVersionAreValidated() {
        val blank = Performance(name = "   ")
        assertTrue(blank.validate().any { it.path == "name" })

        val tooLong = Performance(name = "x".repeat(PerformanceLimits.MAX_NAME_LENGTH + 1))
        assertTrue(tooLong.validate().any { it.path == "name" })

        val wrongSchema = Performance(schemaVersion = 2)
        assertTrue(wrongSchema.validate().any { it.path == "schemaVersion" })

        val blankSfz = Performance(piano = PianoSlot(sfzPath = "  "))
        assertTrue(blankSfz.validate().any { it.path == "piano.sfzPath" })
        assertFalse(Performance(piano = PianoSlot(sfzPath = "/x.sfz")).validate().isNotEmpty())
    }

    @Test
    fun requireValidThrowsWithAllViolations() {
        val invalid = Performance(
            name = "",
            masterGainDb = 100.0f,
            piano = PianoSlot(keyRangeLow = 100, keyRangeHigh = 10),
        )
        val exception = assertFailsWith<PerformanceValidationException> {
            PerformanceValidator.requireValid(invalid)
        }
        val paths = exception.violations.map { it.path }.toSet()
        assertTrue("name" in paths)
        assertTrue("masterGainDb" in paths)
        assertTrue("piano.keyRange" in paths)
        assertTrue(exception.message!!.contains("Invalid performance"))
    }

    @Test
    fun cloneWithNameValidatesAndCopies() {
        val original = Performance(name = "A")
        val clone = original.cloneWithName("B")
        assertEquals("B", clone.name)
        assertEquals(original, clone.copy(name = "A"))
        assertFailsWith<PerformanceValidationException> {
            original.cloneWithName(" ")
        }
    }
}
