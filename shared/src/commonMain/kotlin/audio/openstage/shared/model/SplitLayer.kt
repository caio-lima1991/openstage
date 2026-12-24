// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.model

/** Stable identifier for the three fixed instrument slots. */
enum class SlotId(val displayName: String) {
    PIANO("piano"),
    ORGAN("organ"),
    SYNTH("synth"),
}

/** Key zone assigned to one slot. */
data class SlotRange(
    val slot: SlotId,
    val low: Int,
    val high: Int,
) {
    fun contains(note: Int): Boolean = note in low..high

    fun overlaps(other: SlotRange): Boolean = low <= other.high && other.low <= high
}

enum class PerformanceLayout {
    LAYER,
    SPLIT,
}

/** Key-range inspection and split/layer transformations. */
object SplitLayer {
    fun rangeOf(performance: Performance, slot: SlotId): SlotRange = when (slot) {
        SlotId.PIANO -> SlotRange(SlotId.PIANO, performance.piano.keyRangeLow, performance.piano.keyRangeHigh)
        SlotId.ORGAN -> SlotRange(SlotId.ORGAN, performance.organ.keyRangeLow, performance.organ.keyRangeHigh)
        SlotId.SYNTH -> SlotRange(SlotId.SYNTH, performance.synth.keyRangeLow, performance.synth.keyRangeHigh)
    }

    fun isEnabled(performance: Performance, slot: SlotId): Boolean = when (slot) {
        SlotId.PIANO -> performance.piano.enabled
        SlotId.ORGAN -> performance.organ.enabled
        SlotId.SYNTH -> performance.synth.enabled
    }

    fun enabledRanges(performance: Performance): List<SlotRange> =
        SlotId.entries
            .filter { isEnabled(performance, it) }
            .map { rangeOf(performance, it) }
            .sortedWith(compareBy<SlotRange> { it.low }.thenBy { it.high }.thenBy { it.slot.ordinal })

    fun allRanges(performance: Performance): List<SlotRange> =
        SlotId.entries.map { rangeOf(performance, it) }

    /** True when two or more enabled slots have pairwise disjoint key zones. */
    fun isSplit(performance: Performance): Boolean {
        val ranges = enabledRanges(performance)
        if (ranges.size < 2) return false
        return ranges.zipWithNext().all { (lower, upper) -> lower.high < upper.low }
    }

    /** True when two or more enabled slots share a non-empty common key zone. */
    fun isLayer(performance: Performance): Boolean {
        val ranges = enabledRanges(performance)
        if (ranges.size < 2) return false
        return ranges.maxOf { it.low } <= ranges.minOf { it.high }
    }

    private fun validateSlotRanges(performance: Performance): List<DomainViolation> =
        allRanges(performance).mapNotNull { range ->
            when {
                range.low !in 0..127 || range.high !in 0..127 -> DomainViolation(
                    "${range.slot.displayName}.keyRange",
                    "key range must be inside 0..127, got ${range.low}..${range.high}",
                )
                range.low > range.high -> DomainViolation(
                    "${range.slot.displayName}.keyRange",
                    "keyRangeLow ${range.low} must be <= keyRangeHigh ${range.high}",
                )
                else -> null
            }
        }

    fun validateLayer(performance: Performance): List<DomainViolation> {
        val baseErrors = validateSlotRanges(performance)
        if (baseErrors.isNotEmpty()) return baseErrors

        val enabled = enabledRanges(performance)
        if (enabled.size < 2) {
            return listOf(
                DomainViolation(
                    "layout",
                    "layer requires at least two enabled slots",
                ),
            )
        }
        val maxLow = enabled.maxOf { it.low }
        val minHigh = enabled.minOf { it.high }
        return if (maxLow <= minHigh) {
            emptyList()
        } else {
            listOf(
                DomainViolation(
                    "layout",
                    "layer zones have no common overlap (max low $maxLow > min high $minHigh)",
                ),
            )
        }
    }

    fun validateSplit(performance: Performance): List<DomainViolation> {
        val baseErrors = validateSlotRanges(performance)
        if (baseErrors.isNotEmpty()) return baseErrors

        val enabled = enabledRanges(performance)
        if (enabled.size < 2) {
            return listOf(
                DomainViolation(
                    "layout",
                    "split requires at least two enabled slots",
                ),
            )
        }
        val errors = mutableListOf<DomainViolation>()
        for (i in enabled.indices) {
            for (j in i + 1 until enabled.size) {
                val a = enabled[i]
                val b = enabled[j]
                if (a.overlaps(b)) {
                    errors += DomainViolation(
                        "layout",
                        "split zones for ${a.slot.displayName} (${a.low}..${a.high}) and " +
                            "${b.slot.displayName} (${b.low}..${b.high}) overlap",
                    )
                }
            }
        }
        return errors
    }

    fun validateLayout(
        performance: Performance,
        layout: PerformanceLayout,
    ): List<DomainViolation> = when (layout) {
        PerformanceLayout.LAYER -> validateLayer(performance)
        PerformanceLayout.SPLIT -> validateSplit(performance)
    }

    /**
     * Applies a layer: enables [slots] and assigns all of them the same
     * [keyLow]..[keyHigh] zone. Slots not in [slots] are disabled when
     * [disableOtherSlots] is true.
     */
    fun applyLayer(
        performance: Performance,
        slots: Set<SlotId> = setOf(SlotId.PIANO, SlotId.ORGAN, SlotId.SYNTH),
        keyLow: Int = 0,
        keyHigh: Int = 127,
        disableOtherSlots: Boolean = false,
    ): Performance {
        require(slots.isNotEmpty()) { "a layer needs at least one slot" }
        require(keyLow in 0..127 && keyHigh in 0..127) {
            "layer key range must be inside 0..127, got $keyLow..$keyHigh"
        }
        require(keyLow <= keyHigh) {
            "layer keyLow $keyLow must be <= keyHigh $keyHigh"
        }
        fun layerSlot(
            slot: SlotId,
            enabled: Boolean,
            low: Int,
            high: Int,
        ): Triple<Boolean, Int, Int> = when {
            slot in slots -> Triple(true, keyLow, keyHigh)
            disableOtherSlots -> Triple(false, low, high)
            else -> Triple(enabled, low, high)
        }

        val piano = layerSlot(
            SlotId.PIANO,
            performance.piano.enabled,
            performance.piano.keyRangeLow,
            performance.piano.keyRangeHigh,
        )
        val organ = layerSlot(
            SlotId.ORGAN,
            performance.organ.enabled,
            performance.organ.keyRangeLow,
            performance.organ.keyRangeHigh,
        )
        val synth = layerSlot(
            SlotId.SYNTH,
            performance.synth.enabled,
            performance.synth.keyRangeLow,
            performance.synth.keyRangeHigh,
        )
        val updated = performance.copy(
            piano = performance.piano.copy(
                enabled = piano.first,
                keyRangeLow = piano.second,
                keyRangeHigh = piano.third,
            ),
            organ = performance.organ.copy(
                enabled = organ.first,
                keyRangeLow = organ.second,
                keyRangeHigh = organ.third,
            ),
            synth = performance.synth.copy(
                enabled = synth.first,
                keyRangeLow = synth.second,
                keyRangeHigh = synth.third,
            ),
        )
        PerformanceValidator.requireValid(updated)
        val layoutErrors = validateLayer(updated)
        if (layoutErrors.isNotEmpty()) {
            throw PerformanceValidationException(layoutErrors)
        }
        return updated
    }

    /**
     * Applies a split using the supplied zones. Each zone must have a unique
     * slot, valid bounds, and zones must not overlap. Slots omitted from
     * [zones] keep their existing settings unless [disableOtherSlots] is true.
     */
    fun applySplit(
        performance: Performance,
        zones: List<SlotRange>,
        disableOtherSlots: Boolean = false,
    ): Performance {
        require(zones.size >= 2) { "a split needs at least two zones" }
        require(zones.map { it.slot }.distinct().size == zones.size) {
            "split zones must use distinct slots"
        }
        for (zone in zones) {
            require(zone.low in 0..127 && zone.high in 0..127) {
                "split zone ${zone.slot.displayName} must be inside 0..127"
            }
            require(zone.low <= zone.high) {
                "split zone ${zone.slot.displayName} low ${zone.low} must be <= high ${zone.high}"
            }
        }
        val sorted = zones.sortedBy { it.low }
        for (i in 0 until sorted.size - 1) {
            require(sorted[i].high < sorted[i + 1].low) {
                "split zones ${sorted[i].slot.displayName} and " +
                    "${sorted[i + 1].slot.displayName} must not overlap"
            }
        }
        val zoneBySlot = zones.associateBy { it.slot }
        fun splitSlot(
            slot: SlotId,
            enabled: Boolean,
            low: Int,
            high: Int,
        ): Triple<Boolean, Int, Int> {
            val zone = zoneBySlot[slot]
            return when {
                zone != null -> Triple(true, zone.low, zone.high)
                disableOtherSlots -> Triple(false, low, high)
                else -> Triple(enabled, low, high)
            }
        }

        val piano = splitSlot(
            SlotId.PIANO,
            performance.piano.enabled,
            performance.piano.keyRangeLow,
            performance.piano.keyRangeHigh,
        )
        val organ = splitSlot(
            SlotId.ORGAN,
            performance.organ.enabled,
            performance.organ.keyRangeLow,
            performance.organ.keyRangeHigh,
        )
        val synth = splitSlot(
            SlotId.SYNTH,
            performance.synth.enabled,
            performance.synth.keyRangeLow,
            performance.synth.keyRangeHigh,
        )
        val updated = performance.copy(
            piano = performance.piano.copy(
                enabled = piano.first,
                keyRangeLow = piano.second,
                keyRangeHigh = piano.third,
            ),
            organ = performance.organ.copy(
                enabled = organ.first,
                keyRangeLow = organ.second,
                keyRangeHigh = organ.third,
            ),
            synth = performance.synth.copy(
                enabled = synth.first,
                keyRangeLow = synth.second,
                keyRangeHigh = synth.third,
            ),
        )
        PerformanceValidator.requireValid(updated)
        val layoutErrors = validateSplit(updated)
        if (layoutErrors.isNotEmpty()) {
            throw PerformanceValidationException(layoutErrors)
        }
        return updated
    }

    /** Convenience two-way split around [splitPoint] (inclusive lower side). */
    fun applyTwoWaySplit(
        performance: Performance,
        splitPoint: Int,
        lowerSlot: SlotId = SlotId.PIANO,
        upperSlot: SlotId = SlotId.ORGAN,
        disableOtherSlots: Boolean = false,
    ): Performance {
        require(splitPoint in 0..126) {
            "splitPoint must be in 0..126 so both sides are non-empty, got $splitPoint"
        }
        require(lowerSlot != upperSlot) { "lowerSlot and upperSlot must differ" }
        return applySplit(
            performance = performance,
            zones = listOf(
                SlotRange(lowerSlot, 0, splitPoint),
                SlotRange(upperSlot, splitPoint + 1, 127),
            ),
            disableOtherSlots = disableOtherSlots,
        )
    }
}
