// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.model

import audio.openstage.shared.json.PerformanceJson
import kotlinx.serialization.Serializable
import kotlinx.serialization.encodeToString

/** How a preset is meant to be used. */
@Serializable
enum class PresetKind {
    FULL,
    LAYER,
    SPLIT,
}

/** Named performance preset. */
@Serializable
data class Preset(
    val name: String,
    val kind: PresetKind = PresetKind.FULL,
    val performance: Performance,
) {
    /** Validates name, domain values and the layout implied by [kind]. */
    fun validate(): List<DomainViolation> {
        val errors = mutableListOf<DomainViolation>()
        if (name.isBlank()) {
            errors += DomainViolation("preset.name", "must not be blank")
        } else if (name.length > PerformanceLimits.MAX_NAME_LENGTH) {
            errors += DomainViolation(
                "preset.name",
                "must be at most ${PerformanceLimits.MAX_NAME_LENGTH} characters",
            )
        }
        errors += PerformanceValidator.validate(performance)
        if (errors.isEmpty()) {
            when (kind) {
                PresetKind.FULL -> Unit
                PresetKind.LAYER -> errors += SplitLayer.validateLayer(performance)
                PresetKind.SPLIT -> errors += SplitLayer.validateSplit(performance)
            }
        }
        return errors
    }

    fun requireValid(): Preset {
        val violations = validate()
        if (violations.isNotEmpty()) {
            throw PerformanceValidationException(violations)
        }
        return this
    }

    /** Returns a validated deep copy with a new preset name. */
    fun cloneWithName(newName: String): Preset {
        val cloned = copy(
            name = newName,
            performance = performance.cloneWithName(newName),
        )
        return cloned.requireValid()
    }

    /**
     * Applies this preset's slot layout (enabled flags and key ranges) to
     * [target] while keeping the target's sound parameters.
     */
    fun applyLayoutTo(target: Performance): Performance {
        requireValid()
        if (kind == PresetKind.FULL) {
            return performance.cloneWithName(target.name).requireValid()
        }
        val source = performance
        val updated = target.copy(
            piano = target.piano.copy(
                enabled = source.piano.enabled,
                keyRangeLow = source.piano.keyRangeLow,
                keyRangeHigh = source.piano.keyRangeHigh,
            ),
            organ = target.organ.copy(
                enabled = source.organ.enabled,
                keyRangeLow = source.organ.keyRangeLow,
                keyRangeHigh = source.organ.keyRangeHigh,
            ),
            synth = target.synth.copy(
                enabled = source.synth.enabled,
                keyRangeLow = source.synth.keyRangeLow,
                keyRangeHigh = source.synth.keyRangeHigh,
            ),
        ).requireValid()
        val layoutErrors = SplitLayer.validateLayout(updated, kind.layout())
        if (layoutErrors.isNotEmpty()) {
            throw PerformanceValidationException(layoutErrors)
        }
        return updated
    }

    private fun PresetKind.layout(): PerformanceLayout = when (this) {
        PresetKind.LAYER -> PerformanceLayout.LAYER
        PresetKind.SPLIT -> PerformanceLayout.SPLIT
        PresetKind.FULL -> error("FULL preset has no split/layer layout")
    }
}

/** Factory and application helpers for [Preset]s. */
object PresetUtils {
    fun layerPreset(
        name: String,
        base: Performance = Performance(),
        slots: Set<SlotId> = setOf(SlotId.PIANO, SlotId.ORGAN, SlotId.SYNTH),
        keyLow: Int = 0,
        keyHigh: Int = 127,
        disableOtherSlots: Boolean = false,
    ): Preset {
        val layered = SplitLayer.applyLayer(
            performance = base,
            slots = slots,
            keyLow = keyLow,
            keyHigh = keyHigh,
            disableOtherSlots = disableOtherSlots,
        )
        return Preset(
            name = name,
            kind = PresetKind.LAYER,
            performance = layered.copy(name = name).requireValid(),
        ).requireValid()
    }

    fun splitPreset(
        name: String,
        base: Performance = Performance(),
        zones: List<SlotRange>,
        disableOtherSlots: Boolean = true,
    ): Preset {
        val split = SplitLayer.applySplit(
            performance = base,
            zones = zones,
            disableOtherSlots = disableOtherSlots,
        )
        return Preset(
            name = name,
            kind = PresetKind.SPLIT,
            performance = split.copy(name = name).requireValid(),
        ).requireValid()
    }

    fun twoWaySplitPreset(
        name: String,
        base: Performance = Performance(),
        splitPoint: Int,
        lowerSlot: SlotId = SlotId.PIANO,
        upperSlot: SlotId = SlotId.ORGAN,
        disableOtherSlots: Boolean = true,
    ): Preset {
        val split = SplitLayer.applyTwoWaySplit(
            performance = base,
            splitPoint = splitPoint,
            lowerSlot = lowerSlot,
            upperSlot = upperSlot,
            disableOtherSlots = disableOtherSlots,
        )
        return Preset(
            name = name,
            kind = PresetKind.SPLIT,
            performance = split.copy(name = name).requireValid(),
        ).requireValid()
    }

    fun clone(source: Preset, newName: String): Preset = source.cloneWithName(newName)

    /** Applies a full preset, returning a validated copy. */
    fun apply(preset: Preset, fallbackName: String? = null): Performance {
        preset.requireValid()
        val performance = preset.performance
        return if (fallbackName != null && performance.name.isBlank()) {
            performance.copy(name = fallbackName).requireValid()
        } else {
            performance.copy(
                organ = performance.organ.copy(drawbars = performance.organ.drawbars.toList()),
            ).requireValid()
        }
    }
}

/** Serializable collection of presets with create/clone/apply helpers. */
@Serializable
data class PresetBank(
    val presets: List<Preset> = emptyList(),
) {
    fun find(name: String): Preset? = presets.firstOrNull { it.name == name }

    fun require(name: String): Preset =
        find(name) ?: throw NoSuchElementException("Preset not found: $name")

    /** Inserts a preset, replacing an existing entry with the same name. */
    fun upsert(preset: Preset): PresetBank {
        preset.requireValid()
        val updated = if (presets.any { it.name == preset.name }) {
            presets.map { if (it.name == preset.name) preset else it }
        } else {
            presets + preset
        }
        return copy(presets = updated)
    }

    fun remove(name: String): PresetBank =
        copy(presets = presets.filterNot { it.name == name })

    fun createLayerPreset(
        name: String,
        base: Performance = Performance(),
        slots: Set<SlotId> = setOf(SlotId.PIANO, SlotId.ORGAN, SlotId.SYNTH),
        keyLow: Int = 0,
        keyHigh: Int = 127,
        disableOtherSlots: Boolean = false,
    ): PresetBank = upsert(
        PresetUtils.layerPreset(
            name = name,
            base = base,
            slots = slots,
            keyLow = keyLow,
            keyHigh = keyHigh,
            disableOtherSlots = disableOtherSlots,
        ),
    )

    fun createSplitPreset(
        name: String,
        base: Performance = Performance(),
        zones: List<SlotRange>,
        disableOtherSlots: Boolean = true,
    ): PresetBank = upsert(
        PresetUtils.splitPreset(
            name = name,
            base = base,
            zones = zones,
            disableOtherSlots = disableOtherSlots,
        ),
    )

    fun createTwoWaySplitPreset(
        name: String,
        base: Performance = Performance(),
        splitPoint: Int,
        lowerSlot: SlotId = SlotId.PIANO,
        upperSlot: SlotId = SlotId.ORGAN,
        disableOtherSlots: Boolean = true,
    ): PresetBank = upsert(
        PresetUtils.twoWaySplitPreset(
            name = name,
            base = base,
            splitPoint = splitPoint,
            lowerSlot = lowerSlot,
            upperSlot = upperSlot,
            disableOtherSlots = disableOtherSlots,
        ),
    )

    fun clonePreset(sourceName: String, newName: String): PresetBank =
        upsert(require(sourceName).cloneWithName(newName))

    /** Applies a named preset's full performance. */
    fun applyPreset(name: String): Performance = PresetUtils.apply(require(name))

    /** Applies a named split/layer preset's layout to a target performance. */
    fun applyLayout(name: String, target: Performance): Performance =
        require(name).applyLayoutTo(target)

    fun validate(): List<DomainViolation> {
        val errors = mutableListOf<DomainViolation>()
        presets.forEachIndexed { index, preset ->
            errors += preset.validate().map { violation ->
                DomainViolation("presets[$index].${violation.path}", violation.message)
            }
        }
        val duplicates = presets.groupBy { it.name }.filter { it.value.size > 1 }.keys.sorted()
        for (name in duplicates) {
            errors += DomainViolation("presets", "duplicate preset name '$name'")
        }
        return errors
    }
}

/** Deterministic JSON codec for [PresetBank]. */
object PresetBankJson {
    fun encode(bank: PresetBank): String {
        val violations = bank.validate()
        if (violations.isNotEmpty()) {
            throw PerformanceValidationException(violations)
        }
        return PerformanceJson.compact.encodeToString(bank)
    }

    fun decode(json: String): PresetBank {
        val bank = PerformanceJson.compact.decodeFromString<PresetBank>(json)
        val violations = bank.validate()
        if (violations.isNotEmpty()) {
            throw PerformanceValidationException(violations)
        }
        return bank
    }
}
