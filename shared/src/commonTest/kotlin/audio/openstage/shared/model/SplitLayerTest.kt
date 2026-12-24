// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.model

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertFalse
import kotlin.test.assertNotEquals
import kotlin.test.assertTrue

class SplitLayerTest {
    @Test
    fun defaultEnabledSlotsCanBeLayered() {
        val base = Performance(
            piano = PianoSlot(enabled = true),
            organ = OrganSlot(enabled = true),
            synth = SynthSlot(enabled = true),
        )
        val layered = SplitLayer.applyLayer(base)
        assertTrue(SplitLayer.isLayer(layered))
        assertFalse(SplitLayer.isSplit(layered))
        assertTrue(SplitLayer.validateLayer(layered).isEmpty())
        assertTrue(SplitLayer.validateSplit(layered).isNotEmpty())
        assertEquals(setOf(SlotId.PIANO, SlotId.ORGAN, SlotId.SYNTH), SplitLayer.enabledRanges(layered).map { it.slot }.toSet())
    }

    @Test
    fun layerRequiresCommonOverlap() {
        val separated = Performance(
            piano = PianoSlot(enabled = true, keyRangeLow = 0, keyRangeHigh = 40),
            organ = OrganSlot(enabled = true, keyRangeLow = 41, keyRangeHigh = 127),
        )
        val errors = SplitLayer.validateLayer(separated)
        assertTrue(errors.any { it.path == "layout" && it.message.contains("no common overlap") })
        assertFalse(SplitLayer.isLayer(separated))
        assertTrue(SplitLayer.isSplit(separated))
        assertTrue(SplitLayer.validateSplit(separated).isEmpty())
    }

    @Test
    fun applyLayerSubsetCanDisableOtherSlots() {
        val layered = SplitLayer.applyLayer(
            performance = Performance(),
            slots = setOf(SlotId.PIANO, SlotId.ORGAN),
            keyLow = 12,
            keyHigh = 96,
            disableOtherSlots = true,
        )
        assertTrue(layered.piano.enabled)
        assertTrue(layered.organ.enabled)
        assertFalse(layered.synth.enabled)
        assertEquals(12, layered.piano.keyRangeLow)
        assertEquals(96, layered.piano.keyRangeHigh)
        assertEquals(12, layered.organ.keyRangeLow)
        assertEquals(96, layered.organ.keyRangeHigh)
        assertTrue(SplitLayer.validateLayer(layered).isEmpty())
    }

    @Test
    fun applyTwoWaySplitProducesDisjointZones() {
        val split = SplitLayer.applyTwoWaySplit(
            performance = Performance(),
            splitPoint = 60,
            lowerSlot = SlotId.PIANO,
            upperSlot = SlotId.SYNTH,
            disableOtherSlots = true,
        )
        assertEquals(listOf(0, 60), listOf(split.piano.keyRangeLow, split.piano.keyRangeHigh))
        assertEquals(listOf(61, 127), listOf(split.synth.keyRangeLow, split.synth.keyRangeHigh))
        assertFalse(split.organ.enabled)
        assertTrue(SplitLayer.isSplit(split))
        assertTrue(SplitLayer.validateSplit(split).isEmpty())
        assertTrue(SplitLayer.rangeOf(split, SlotId.PIANO).contains(60))
        assertFalse(SplitLayer.rangeOf(split, SlotId.PIANO).contains(61))
        assertTrue(SplitLayer.rangeOf(split, SlotId.SYNTH).contains(61))
    }

    @Test
    fun splitRejectsOverlapAndInvalidBounds() {
        val base = Performance()
        assertFailsWith<IllegalArgumentException> {
            SplitLayer.applySplit(
                base,
                listOf(
                    SlotRange(SlotId.PIANO, 0, 70),
                    SlotRange(SlotId.ORGAN, 60, 127),
                ),
                disableOtherSlots = true,
            )
        }
        assertFailsWith<IllegalArgumentException> {
            SplitLayer.applySplit(
                base,
                listOf(SlotRange(SlotId.PIANO, 0, 70), SlotRange(SlotId.PIANO, 80, 127)),
                disableOtherSlots = true,
            )
        }
        assertFailsWith<IllegalArgumentException> {
            SplitLayer.applyTwoWaySplit(base, splitPoint = 127)
        }
        assertFailsWith<IllegalArgumentException> {
            SplitLayer.applyLayer(base, keyLow = 80, keyHigh = 20)
        }
    }

    @Test
    fun overlappingEnabledSlotsFailSplitValidation() {
        val overlapping = Performance(
            piano = PianoSlot(enabled = true, keyRangeLow = 0, keyRangeHigh = 70),
            organ = OrganSlot(enabled = true, keyRangeLow = 60, keyRangeHigh = 127),
        )
        val errors = SplitLayer.validateSplit(overlapping)
        assertTrue(errors.any { it.path == "layout" && it.message.contains("overlap") })
        assertFalse(SplitLayer.isSplit(overlapping))
        assertTrue(SplitLayer.isLayer(overlapping))
    }

    @Test
    fun layerAndSplitPresetsCanBeCreatedClonedAndApplied() {
        val base = Performance(name = "Base", masterGainDb = -6.0f)
        val layerPreset = PresetUtils.layerPreset(
            name = "Layer Piano+Synth",
            base = base,
            slots = setOf(SlotId.PIANO, SlotId.SYNTH),
            keyLow = 24,
            keyHigh = 108,
            disableOtherSlots = true,
        )
        assertEquals(PresetKind.LAYER, layerPreset.kind)
        assertEquals("Layer Piano+Synth", layerPreset.performance.name)
        assertTrue(layerPreset.validate().isEmpty())
        assertTrue(SplitLayer.validateLayer(layerPreset.performance).isEmpty())

        val splitPreset = PresetUtils.twoWaySplitPreset(
            name = "Split 48",
            base = base,
            splitPoint = 48,
            lowerSlot = SlotId.PIANO,
            upperSlot = SlotId.ORGAN,
        )
        assertEquals(PresetKind.SPLIT, splitPreset.kind)
        assertTrue(splitPreset.validate().isEmpty())
        assertTrue(SplitLayer.validateSplit(splitPreset.performance).isEmpty())

        val cloned = PresetUtils.clone(splitPreset, "Split 48 Copy")
        assertEquals("Split 48 Copy", cloned.name)
        assertEquals("Split 48 Copy", cloned.performance.name)
        assertNotEquals(splitPreset.name, cloned.name)
        assertEquals(splitPreset.performance.copy(name = "Split 48 Copy"), cloned.performance)

        val applied = PresetUtils.apply(splitPreset)
        assertEquals(splitPreset.performance, applied)
        assertNotEquals(base, applied)

        val target = Performance(
            name = "Target",
            masterGainDb = -12.0f,
            piano = PianoSlot(volumeDb = -20.0f),
            organ = OrganSlot(volumeDb = -18.0f),
        )
        val withLayout = splitPreset.applyLayoutTo(target)
        assertEquals(-12.0f, withLayout.masterGainDb)
        assertEquals(-20.0f, withLayout.piano.volumeDb)
        assertEquals(48, withLayout.piano.keyRangeHigh)
        assertEquals(49, withLayout.organ.keyRangeLow)
        assertTrue(SplitLayer.validateSplit(withLayout).isEmpty())
    }

    @Test
    fun presetBankSupportsUpsertCloneApplyAndJsonRoundTrip() {
        val base = Performance(name = "Bank Base")
        val bank = PresetBank()
            .createTwoWaySplitPreset("Split A", base, splitPoint = 60)
            .createLayerPreset(
                "Layer B",
                base,
                slots = setOf(SlotId.PIANO, SlotId.ORGAN),
                disableOtherSlots = true,
            )
        assertEquals(2, bank.presets.size)
        val appliedLayer = PresetUtils.apply(bank.require("Layer B"))
        assertTrue(appliedLayer.piano.enabled && appliedLayer.organ.enabled)
        assertFalse(appliedLayer.synth.enabled)
        assertEquals(0, appliedLayer.piano.keyRangeLow)
        assertEquals(127, appliedLayer.organ.keyRangeHigh)
        assertTrue(bank.validate().isEmpty())

        val replaced = bank.createTwoWaySplitPreset("Split A", base, splitPoint = 72)
        assertEquals(2, replaced.presets.size)
        assertEquals(72, replaced.require("Split A").performance.piano.keyRangeHigh)

        val clonedBank = bank.clonePreset("Split A", "Split A Clone")
        assertEquals(3, clonedBank.presets.size)
        assertEquals("Split A Clone", clonedBank.require("Split A Clone").performance.name)

        val applied = bank.applyPreset("Split A")
        assertEquals(bank.require("Split A").performance, applied)

        val target = Performance(name = "Target", masterGainDb = -9.0f)
        val layoutApplied = bank.applyLayout("Split A", target)
        assertEquals(-9.0f, layoutApplied.masterGainDb)
        assertTrue(SplitLayer.validateSplit(layoutApplied).isEmpty())

        val encoded = PresetBankJson.encode(bank)
        assertEquals(bank, PresetBankJson.decode(encoded))
        assertEquals(encoded, PresetBankJson.encode(PresetBankJson.decode(encoded)))

        val removed = bank.remove("Layer B")
        assertEquals(1, removed.presets.size)
        assertFailsWith<NoSuchElementException> { bank.require("missing") }
    }
}
