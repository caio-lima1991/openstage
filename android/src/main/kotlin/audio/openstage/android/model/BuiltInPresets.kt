// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android.model

import audio.openstage.shared.model.DelaySettings
import audio.openstage.shared.model.DriveSettings
import audio.openstage.shared.model.EqSettings
import audio.openstage.shared.model.FxModType
import audio.openstage.shared.model.FxSettings
import audio.openstage.shared.model.LeslieSpeed
import audio.openstage.shared.model.ModSettings
import audio.openstage.shared.model.OrganSlot
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PerformanceValidator
import audio.openstage.shared.model.PianoSlot
import audio.openstage.shared.model.Preset
import audio.openstage.shared.model.PresetBank
import audio.openstage.shared.model.PresetKind
import audio.openstage.shared.model.PresetUtils
import audio.openstage.shared.model.ReverbSettings
import audio.openstage.shared.model.SlotId
import audio.openstage.shared.model.SynthSlot
import audio.openstage.shared.model.SynthWaveform

/**
 * Embedded stage configuration pack. Every preset is validated through the
 * shared domain model before it is exposed to the UI.
 */
object BuiltInPresets {
    const val FULL = "Full"
    const val LAYER_PIANO_PAD = "Layer Piano+Pad"
    const val SPLIT_ORGAN_PIANO = "Split Organ/Piano"

    private fun basePerformance(): Performance = Performance(
        name = "Full",
        masterGainDb = 0.0f,
        piano = PianoSlot(
            enabled = true,
            volumeDb = -3.0f,
            transpose = 0,
            keyRangeLow = 0,
            keyRangeHigh = 127,
        ),
        organ = OrganSlot(
            enabled = false,
            volumeDb = -6.0f,
            transpose = 0,
            keyRangeLow = 0,
            keyRangeHigh = 127,
            drawbars = OrganSlot.DEFAULT_DRAWBARS,
            percussionEnabled = false,
            leslieSpeed = LeslieSpeed.SLOW,
        ),
        synth = SynthSlot(
            enabled = false,
            volumeDb = -9.0f,
            transpose = 0,
            keyRangeLow = 0,
            keyRangeHigh = 127,
            waveform = SynthWaveform.SAW,
            cutoffHz = 8000.0f,
            resonance = 0.2f,
            attackMs = 5.0f,
            releaseMs = 160.0f,
        ),
        fx = FxSettings(
            enabled = true,
            eq = EqSettings(
                enabled = true,
                lowDb = 0.0f,
                midDb = 0.0f,
                highDb = 0.0f,
            ),
            drive = DriveSettings(enabled = true, drive = 0.0f, mix = 1.0f),
            mod = ModSettings(
                enabled = false,
                type = FxModType.CHORUS,
                rateHz = 0.5f,
                depth = 0.5f,
                mix = 0.4f,
            ),
            delay = DelaySettings(
                enabled = false,
                timeMs = 300.0f,
                feedback = 0.3f,
                mix = 0.2f,
            ),
            reverb = ReverbSettings(
                enabled = true,
                roomSize = 0.45f,
                decay = 0.35f,
                mix = 0.12f,
            ),
        ),
    )

    fun presets(): List<Preset> {
        val full = Preset(
            name = FULL,
            kind = PresetKind.FULL,
            performance = basePerformance().also { PerformanceValidator.requireValid(it) },
        ).requireValid()

        val layerBase = basePerformance().copy(
            name = LAYER_PIANO_PAD,
            synth = basePerformance().synth.copy(
                enabled = true,
                volumeDb = -12.0f,
                waveform = SynthWaveform.TRIANGLE,
                cutoffHz = 3600.0f,
                resonance = 0.25f,
                attackMs = 60.0f,
                releaseMs = 650.0f,
            ),
            fx = basePerformance().fx.copy(
                enabled = true,
                mod = ModSettings(
                    enabled = true,
                    type = FxModType.CHORUS,
                    rateHz = 0.6f,
                    depth = 0.5f,
                    mix = 0.35f,
                ),
                reverb = ReverbSettings(
                    enabled = true,
                    roomSize = 0.6f,
                    decay = 0.5f,
                    mix = 0.18f,
                ),
            ),
        )
        val layer = PresetUtils.layerPreset(
            name = LAYER_PIANO_PAD,
            base = layerBase,
            slots = setOf(SlotId.PIANO, SlotId.SYNTH),
            keyLow = 0,
            keyHigh = 127,
            disableOtherSlots = true,
        )

        val splitBase = basePerformance().copy(
            name = SPLIT_ORGAN_PIANO,
            organ = basePerformance().organ.copy(
                enabled = true,
                volumeDb = -5.0f,
                drawbars = listOf(8, 8, 6, 4, 2, 0, 0, 0, 0),
                percussionEnabled = true,
                leslieSpeed = LeslieSpeed.SLOW,
            ),
            fx = basePerformance().fx.copy(
                enabled = true,
                reverb = ReverbSettings(
                    enabled = true,
                    roomSize = 0.35f,
                    decay = 0.25f,
                    mix = 0.10f,
                ),
            ),
        )
        val split = PresetUtils.twoWaySplitPreset(
            name = SPLIT_ORGAN_PIANO,
            base = splitBase,
            splitPoint = 59,
            lowerSlot = SlotId.PIANO,
            upperSlot = SlotId.ORGAN,
            disableOtherSlots = true,
        )

        return listOf(full, layer, split).onEach { it.requireValid() }
    }

    fun bank(): PresetBank = PresetBank(presets = presets())

    /** Built-ins win on name collisions so the configuration pack is always present. */
    fun mergeWithUserBank(userBank: PresetBank): PresetBank {
        val builtIns = presets()
        val builtInNames = builtIns.map { it.name }.toSet()
        val merged = PresetBank(
            presets = builtIns + userBank.presets.filterNot {
                it.name in builtInNames
            },
        )
        val violations = merged.validate()
        if (violations.isNotEmpty()) {
            // A corrupt user preset must not prevent the stage from starting.
            return PresetBank(presets = builtIns)
        }
        return merged
    }

    fun defaultPerformance(): Performance = presets().first().performance
}
