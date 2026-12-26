// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.json

import audio.openstage.shared.model.DelaySettings
import audio.openstage.shared.model.DriveSettings
import audio.openstage.shared.model.EqSettings
import audio.openstage.shared.model.FxModType
import audio.openstage.shared.model.FxSettings
import audio.openstage.shared.model.LeslieSpeed
import audio.openstage.shared.model.MidiCcBinding
import audio.openstage.shared.model.MidiCcMap
import audio.openstage.shared.model.MidiCcTarget
import audio.openstage.shared.model.ModSettings
import audio.openstage.shared.model.OrganSlot
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PerformanceValidationException
import audio.openstage.shared.model.PianoSlot
import audio.openstage.shared.model.ReverbSettings
import audio.openstage.shared.model.SynthSlot
import audio.openstage.shared.model.SynthWaveform
import kotlinx.serialization.SerializationException
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertTrue

class PerformanceSerializationTest {
    private fun complexPerformance() = Performance(
        schemaVersion = 1,
        name = "Stage Grande",
        masterGainDb = -4.5f,
        piano = PianoSlot(
            enabled = true,
            volumeDb = -2.0f,
            transpose = -2,
            keyRangeLow = 21,
            keyRangeHigh = 72,
            sfzPath = "/sounds/grand.sfz",
        ),
        organ = OrganSlot(
            enabled = true,
            volumeDb = -7.5f,
            transpose = 1,
            keyRangeLow = 40,
            keyRangeHigh = 96,
            drawbars = listOf(8, 6, 4, 2, 1, 0, 0, 0, 0),
            percussionEnabled = true,
            leslieSpeed = LeslieSpeed.FAST,
        ),
        synth = SynthSlot(
            enabled = true,
            volumeDb = -10.0f,
            transpose = 0,
            keyRangeLow = 0,
            keyRangeHigh = 127,
            waveform = SynthWaveform.SQUARE,
            cutoffHz = 2400.0f,
            resonance = 0.65f,
            attackMs = 12.0f,
            releaseMs = 250.0f,
            osc2Waveform = SynthWaveform.PULSE,
            osc2Mix = 0.45f,
            osc2Semitones = -7.0f,
            unisonVoices = 3,
            unisonDetune = 0.6f,
            filterEnvAmount = 0.7f,
            filterEnvAttackMs = 15.0f,
            filterEnvDecayMs = 280.0f,
            filterEnvSustain = 0.35f,
            filterEnvReleaseMs = 190.0f,
            drive = 0.3f,
            velocitySensitivity = 0.85f,
            lfoRateHz = 5.2f,
            lfoPitchSemitones = 1.5f,
            lfoCutoffDepth = 0.35f,
        ),
        fx = FxSettings(
            enabled = true,
            eq = EqSettings(enabled = true, lowDb = 3.0f, midDb = -1.5f, highDb = 2.5f),
            drive = DriveSettings(enabled = true, drive = 0.4f, mix = 0.6f),
            mod = ModSettings(
                enabled = true,
                type = FxModType.TREMOLO,
                rateHz = 5.5f,
                depth = 0.75f,
                mix = 0.8f,
            ),
            delay = DelaySettings(enabled = true, timeMs = 380.0f, feedback = 0.42f, mix = 0.33f),
            reverb = ReverbSettings(enabled = true, roomSize = 0.8f, decay = 0.65f, mix = 0.2f),
        ),
        midiCc = MidiCcMap(
            bindings = listOf(
                MidiCcBinding(controller = 7, target = MidiCcTarget.MASTER_GAIN_DB, minValue = -60.0f, maxValue = 6.0f),
                MidiCcBinding(controller = 1, target = MidiCcTarget.FX_MOD_RATE_HZ, minValue = 0.5f, maxValue = 8.0f),
                MidiCcBinding(controller = 20, target = MidiCcTarget.ORGAN_DRAWBAR_2, minValue = 0.0f, maxValue = 8.0f),
                MidiCcBinding(controller = 74, target = MidiCcTarget.SYNTH_CUTOFF_HZ, minValue = 100.0f, maxValue = 12_000.0f),
                MidiCcBinding(controller = 75, target = MidiCcTarget.FX_ENABLE, minValue = 0.0f, maxValue = 1.0f),
                MidiCcBinding(controller = 76, target = MidiCcTarget.FX_DELAY_ENABLE, minValue = 0.0f, maxValue = 1.0f),
            ),
        ),
    )

    @Test
    fun defaultPerformanceRoundTripsDeterministically() {
        val performance = Performance()
        val encoded = PerformanceJson.encode(performance)
        val encodedAgain = PerformanceJson.encode(performance)
        assertEquals(encoded, encodedAgain)
        assertTrue(encoded.startsWith("{\"schemaVersion\":1,\"name\":\"Untitled\",\"masterGainDb\":0.0"))
        assertEquals(performance, PerformanceJson.decode(encoded))
    }

    @Test
    fun complexPerformanceRoundTripsCompactlyAndPretty() {
        val performance = complexPerformance()
        val encoded = PerformanceJson.encode(performance)
        val decoded = PerformanceJson.decode(encoded)
        assertEquals(performance, decoded)
        assertEquals(encoded, PerformanceJson.encode(decoded))

        val pretty = PerformanceJson.encodePretty(performance)
        assertTrue(pretty.contains("\n"))
        assertEquals(performance, PerformanceJson.decode(pretty))
        assertEquals(pretty, PerformanceJson.encodePretty(PerformanceJson.decode(pretty)))
    }

    @Test
    fun jsonIsFieldOrderStable() {
        val encoded = PerformanceJson.encode(complexPerformance())
        val indexes = listOf(
            "\"schemaVersion\"",
            "\"name\"",
            "\"masterGainDb\"",
            "\"piano\"",
            "\"organ\"",
            "\"synth\"",
            "\"fx\"",
            "\"midiCc\"",
        ).map { encoded.indexOf(it) }
        assertTrue(indexes.all { it >= 0 })
        assertEquals(indexes.sorted(), indexes)
    }

    @Test
    fun unknownJsonKeysAreRejected() {
        val encoded = PerformanceJson.encode(Performance())
        val withUnknown = encoded.replaceFirst("{", "{\"unknownKey\":true,")
        assertFailsWith<SerializationException> {
            PerformanceJson.decode(withUnknown)
        }
    }

    @Test
    fun invalidDomainJsonIsRejectedOnDecode() {
        val invalid = PerformanceJson.encode(Performance()).replace("\"Untitled\"", "\" \"")
        assertFailsWith<PerformanceValidationException> {
            PerformanceJson.decode(invalid)
        }
        val unchecked = PerformanceJson.decodeUnvalidated(invalid)
        assertEquals(" ", unchecked.name)
    }

    @Test
    fun schemaOneJsonWithOptionalMidiCcRemainsCompatible() {
        val json = """{"schemaVersion":1,"name":"Legacy","masterGainDb":-3.0,"piano":{"enabled":true,"volumeDb":-3.0,"transpose":0,"keyRangeLow":0,"keyRangeHigh":127,"sfzPath":null},"organ":{"enabled":false,"volumeDb":-3.0,"transpose":0,"keyRangeLow":0,"keyRangeHigh":127,"drawbars":[8,8,6,0,0,0,0,0,0],"percussionEnabled":false,"leslieSpeed":"SLOW"},"synth":{"enabled":false,"volumeDb":-3.0,"transpose":0,"keyRangeLow":0,"keyRangeHigh":127,"waveform":"SAW","cutoffHz":8000.0,"resonance":0.2,"attackMs":5.0,"releaseMs":120.0},"fx":{"enabled":true,"eq":{"enabled":true,"lowDb":0.0,"midDb":0.0,"highDb":0.0},"drive":{"enabled":true,"drive":0.0,"mix":1.0},"mod":{"enabled":false,"type":"CHORUS","rateHz":0.5,"depth":0.5,"mix":0.5},"delay":{"enabled":false,"timeMs":300.0,"feedback":0.3,"mix":0.25},"reverb":{"enabled":false,"roomSize":0.5,"decay":0.5,"mix":0.25}},"midiCc":{"bindings":[{"controller":7,"target":"PIANO_VOLUME_DB","minValue":-60.0,"maxValue":0.0,"enabled":true}]}}"""
        val decoded = PerformanceJson.decode(json)
        assertEquals(1, decoded.schemaVersion)
        assertEquals(MidiCcTarget.PIANO_VOLUME_DB, decoded.midiCc.bindingFor(7)?.target)
        assertEquals(SynthWaveform.SAW, decoded.synth.osc2Waveform)
        assertEquals(0.0f, decoded.synth.osc2Mix)
        assertEquals(1, decoded.synth.unisonVoices)
        assertEquals(0.0f, decoded.synth.unisonDetune)
        assertEquals(0.0f, decoded.synth.drive)
        assertEquals(1.0f, decoded.synth.velocitySensitivity)
        assertEquals(5.0f, decoded.synth.lfoRateHz)
        assertEquals(decoded, PerformanceJson.decode(PerformanceJson.encode(decoded)))
    }

    @Test
    fun nonFiniteValuesCannotBeEncoded() {
        val invalid = Performance(masterGainDb = Float.NaN)
        assertFailsWith<PerformanceValidationException> {
            PerformanceJson.encode(invalid)
        }
        val infinite = Performance(piano = PianoSlot(volumeDb = Float.POSITIVE_INFINITY))
        assertFailsWith<PerformanceValidationException> {
            PerformanceJson.encodePretty(infinite)
        }
    }
}
