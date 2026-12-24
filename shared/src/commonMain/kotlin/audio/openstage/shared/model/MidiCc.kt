// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.model

import kotlinx.serialization.Serializable
import kotlin.math.roundToInt

/** Parameters that can be driven by a MIDI continuous controller. */
@Serializable
enum class MidiCcTarget(
    val parameterPath: String,
    val minValue: Float,
    val maxValue: Float,
    val unit: String,
    val drawbarIndex: Int? = null,
) {
    MASTER_GAIN_DB("masterGainDb", -120.0f, 12.0f, "dB"),
    PIANO_VOLUME_DB("piano.volumeDb", -120.0f, 12.0f, "dB"),
    ORGAN_VOLUME_DB("organ.volumeDb", -120.0f, 12.0f, "dB"),
    SYNTH_VOLUME_DB("synth.volumeDb", -120.0f, 12.0f, "dB"),
    FX_DRIVE("fx.drive.drive", 0.0f, 1.0f, "normalized"),
    FX_DELAY_MIX("fx.delay.mix", 0.0f, 1.0f, "normalized"),
    FX_REVERB_MIX("fx.reverb.mix", 0.0f, 1.0f, "normalized"),
    FX_MOD_RATE_HZ("fx.mod.rateHz", 0.05f, 10.0f, "Hz"),
    SYNTH_CUTOFF_HZ("synth.cutoffHz", 20.0f, 20000.0f, "Hz"),
    ORGAN_DRAWBAR_0("organ.drawbars[0]", 0.0f, 8.0f, "level", drawbarIndex = 0),
    ORGAN_DRAWBAR_1("organ.drawbars[1]", 0.0f, 8.0f, "level", drawbarIndex = 1),
    ORGAN_DRAWBAR_2("organ.drawbars[2]", 0.0f, 8.0f, "level", drawbarIndex = 2),
    ORGAN_DRAWBAR_3("organ.drawbars[3]", 0.0f, 8.0f, "level", drawbarIndex = 3),
    ORGAN_DRAWBAR_4("organ.drawbars[4]", 0.0f, 8.0f, "level", drawbarIndex = 4),
    ORGAN_DRAWBAR_5("organ.drawbars[5]", 0.0f, 8.0f, "level", drawbarIndex = 5),
    ORGAN_DRAWBAR_6("organ.drawbars[6]", 0.0f, 8.0f, "level", drawbarIndex = 6),
    ORGAN_DRAWBAR_7("organ.drawbars[7]", 0.0f, 8.0f, "level", drawbarIndex = 7),
    ORGAN_DRAWBAR_8("organ.drawbars[8]", 0.0f, 8.0f, "level", drawbarIndex = 8),
    FX_ENABLE("fx.enabled", 0.0f, 1.0f, "switch"),
    FX_EQ_ENABLE("fx.eq.enabled", 0.0f, 1.0f, "switch"),
    FX_DRIVE_ENABLE("fx.drive.enabled", 0.0f, 1.0f, "switch"),
    FX_MOD_ENABLE("fx.mod.enabled", 0.0f, 1.0f, "switch"),
    FX_DELAY_ENABLE("fx.delay.enabled", 0.0f, 1.0f, "switch"),
    FX_REVERB_ENABLE("fx.reverb.enabled", 0.0f, 1.0f, "switch"),
    ;

    val isSwitch: Boolean get() = unit == "switch"
}

/** Maps one MIDI CC number to a target parameter range. */
@Serializable
data class MidiCcBinding(
    val controller: Int,
    val target: MidiCcTarget,
    val minValue: Float = target.minValue,
    val maxValue: Float = target.maxValue,
    val enabled: Boolean = true,
)

/** Complete MIDI CC mapping table for a performance. */
@Serializable
data class MidiCcMap(
    val bindings: List<MidiCcBinding> = emptyList(),
) {
    fun bindingFor(controller: Int): MidiCcBinding? {
        if (controller !in 0..127) return null
        return bindings.firstOrNull { it.enabled && it.controller == controller }
    }

    fun bindingForTarget(target: MidiCcTarget): MidiCcBinding? =
        bindings.firstOrNull { it.target == target }

    /**
     * Returns a validated map with [binding] installed. Any previous binding
     * using the same controller or targeting the same parameter is replaced,
     * which keeps the mapping one-to-one and prevents feedback loops between
     * duplicated entries.
     */
    fun withBinding(binding: MidiCcBinding): MidiCcMap {
        val violations = MidiCcValidator.validate(binding)
        require(violations.isEmpty()) {
            violations.joinToString("; ") { "${it.path}: ${it.message}" }
        }
        val updated = copy(
            bindings = bindings.filterNot {
                it.controller == binding.controller || it.target == binding.target
            } + binding,
        )
        val mapViolations = MidiCcValidator.validate(updated)
        require(mapViolations.isEmpty()) {
            mapViolations.joinToString("; ") { "${it.path}: ${it.message}" }
        }
        return updated
    }

    fun withoutController(controller: Int): MidiCcMap {
        require(controller in 0..127) {
            "MIDI CC controller must be in 0..127, got $controller"
        }
        return copy(bindings = bindings.filterNot { it.controller == controller })
    }

    fun withBindingEnabled(controller: Int, enabled: Boolean): MidiCcMap {
        require(controller in 0..127) {
            "MIDI CC controller must be in 0..127, got $controller"
        }
        return copy(
            bindings = bindings.map {
                if (it.controller == controller) it.copy(enabled = enabled) else it
            },
        )
    }
}

object MidiCcValidator {
    const val MAX_BINDINGS = 128

    fun validate(binding: MidiCcBinding, path: String = "midiCc"): List<DomainViolation> {
        val errors = mutableListOf<DomainViolation>()
        if (binding.controller !in 0..127) {
            errors += DomainViolation(
                "$path.controller",
                "MIDI CC number must be in 0..127, got ${binding.controller}",
            )
        }
        if (!binding.minValue.isFinite() || !binding.maxValue.isFinite()) {
            errors += DomainViolation(
                "$path.range",
                "MIDI CC binding range must be finite",
            )
        } else {
            if (binding.minValue < binding.target.minValue || binding.minValue > binding.target.maxValue) {
                errors += DomainViolation(
                    "$path.minValue",
                    "minValue ${binding.minValue} is outside ${binding.target.parameterPath} " +
                        "range ${binding.target.minValue}..${binding.target.maxValue}",
                )
            }
            if (binding.maxValue < binding.target.minValue || binding.maxValue > binding.target.maxValue) {
                errors += DomainViolation(
                    "$path.maxValue",
                    "maxValue ${binding.maxValue} is outside ${binding.target.parameterPath} " +
                        "range ${binding.target.minValue}..${binding.target.maxValue}",
                )
            }
            if (binding.minValue > binding.maxValue) {
                errors += DomainViolation(
                    "$path.range",
                    "minValue ${binding.minValue} must be <= maxValue ${binding.maxValue}",
                )
            }
        }
        return errors
    }

    fun validate(map: MidiCcMap, path: String = "midiCc"): List<DomainViolation> {
        val errors = mutableListOf<DomainViolation>()
        if (map.bindings.size > MAX_BINDINGS) {
            errors += DomainViolation(
                "$path.bindings",
                "at most $MAX_BINDINGS MIDI CC bindings are supported, got ${map.bindings.size}",
            )
        }
        map.bindings.forEachIndexed { index, binding ->
            errors += validate(binding, "$path.bindings[$index]")
        }
        val duplicateControllers = map.bindings
            .groupBy { it.controller }
            .filter { (_, values) -> values.size > 1 }
            .keys
            .sorted()
        for (controller in duplicateControllers) {
            errors += DomainViolation(
                path,
                "controller $controller is mapped more than once",
            )
        }
        val duplicateTargets = map.bindings
            .filter { it.controller in 0..127 }
            .groupBy { it.target }
            .filter { (_, values) -> values.size > 1 }
            .keys
            .sortedBy { it.ordinal }
        for (target in duplicateTargets) {
            errors += DomainViolation(
                path,
                "target ${target.parameterPath} is mapped more than once",
            )
        }
        return errors
    }
}

/** Pure common-code MIDI CC to [Performance] mapping helpers. */
object MidiCcMapper {
    /** Validates a raw 7-bit MIDI CC value. */
    fun normalize(ccValue: Int): Float {
        require(ccValue in 0..127) { "MIDI CC value must be in 0..127, got $ccValue" }
        return ccValue / 127.0f
    }

    /** Maps a raw 7-bit CC value through a validated binding to its target range. */
    fun mapValue(binding: MidiCcBinding, ccValue: Int): Float {
        val violations = MidiCcValidator.validate(binding)
        require(violations.isEmpty()) {
            violations.joinToString("; ") { "${it.path}: ${it.message}" }
        }
        val normalized = normalize(ccValue)
        val value = binding.minValue + (binding.maxValue - binding.minValue) * normalized
        return value.coerceIn(binding.target.minValue, binding.target.maxValue)
    }

    /**
     * Applies a CC message to a copy of [performance]. Messages without an
     * enabled binding or with an unknown target leave the performance intact.
     * When the mapped result equals the current parameter value the original
     * instance is returned unchanged, which makes repeated CC echoes harmless
     * and avoids feedback cycles.
     */
    fun apply(performance: Performance, controller: Int, ccValue: Int): Performance {
        require(controller in 0..127) {
            "MIDI CC controller must be in 0..127, got $controller"
        }
        val binding = performance.midiCc.bindingFor(controller) ?: return performance
        val mapped = mapValue(binding, ccValue)
        val target = binding.target
        val updated = if (target.drawbarIndex != null) {
            val drawbars = performance.organ.drawbars.toMutableList()
            drawbars[target.drawbarIndex] = mapped.roundToInt().coerceIn(0, 8)
            performance.copy(organ = performance.organ.copy(drawbars = drawbars))
        } else {
            when (target) {
                MidiCcTarget.MASTER_GAIN_DB -> performance.copy(masterGainDb = mapped)
                MidiCcTarget.PIANO_VOLUME_DB -> performance.copy(
                    piano = performance.piano.copy(volumeDb = mapped),
                )
                MidiCcTarget.ORGAN_VOLUME_DB -> performance.copy(
                    organ = performance.organ.copy(volumeDb = mapped),
                )
                MidiCcTarget.SYNTH_VOLUME_DB -> performance.copy(
                    synth = performance.synth.copy(volumeDb = mapped),
                )
                MidiCcTarget.SYNTH_CUTOFF_HZ -> performance.copy(
                    synth = performance.synth.copy(cutoffHz = mapped),
                )
                MidiCcTarget.FX_DRIVE -> performance.copy(
                    fx = performance.fx.copy(
                        drive = performance.fx.drive.copy(drive = mapped),
                    ),
                )
                MidiCcTarget.FX_DELAY_MIX -> performance.copy(
                    fx = performance.fx.copy(
                        delay = performance.fx.delay.copy(mix = mapped),
                    ),
                )
                MidiCcTarget.FX_REVERB_MIX -> performance.copy(
                    fx = performance.fx.copy(
                        reverb = performance.fx.reverb.copy(mix = mapped),
                    ),
                )
                MidiCcTarget.FX_MOD_RATE_HZ -> performance.copy(
                    fx = performance.fx.copy(
                        mod = performance.fx.mod.copy(rateHz = mapped),
                    ),
                )
                MidiCcTarget.FX_ENABLE -> performance.copy(
                    fx = performance.fx.copy(enabled = mapped >= 0.5f),
                )
                MidiCcTarget.FX_EQ_ENABLE -> performance.copy(
                    fx = performance.fx.copy(
                        eq = performance.fx.eq.copy(enabled = mapped >= 0.5f),
                    ),
                )
                MidiCcTarget.FX_DRIVE_ENABLE -> performance.copy(
                    fx = performance.fx.copy(
                        drive = performance.fx.drive.copy(enabled = mapped >= 0.5f),
                    ),
                )
                MidiCcTarget.FX_MOD_ENABLE -> performance.copy(
                    fx = performance.fx.copy(
                        mod = performance.fx.mod.copy(enabled = mapped >= 0.5f),
                    ),
                )
                MidiCcTarget.FX_DELAY_ENABLE -> performance.copy(
                    fx = performance.fx.copy(
                        delay = performance.fx.delay.copy(enabled = mapped >= 0.5f),
                    ),
                )
                MidiCcTarget.FX_REVERB_ENABLE -> performance.copy(
                    fx = performance.fx.copy(
                        reverb = performance.fx.reverb.copy(enabled = mapped >= 0.5f),
                    ),
                )
                MidiCcTarget.ORGAN_DRAWBAR_0,
                MidiCcTarget.ORGAN_DRAWBAR_1,
                MidiCcTarget.ORGAN_DRAWBAR_2,
                MidiCcTarget.ORGAN_DRAWBAR_3,
                MidiCcTarget.ORGAN_DRAWBAR_4,
                MidiCcTarget.ORGAN_DRAWBAR_5,
                MidiCcTarget.ORGAN_DRAWBAR_6,
                MidiCcTarget.ORGAN_DRAWBAR_7,
                MidiCcTarget.ORGAN_DRAWBAR_8,
                -> performance
            }
        }
        PerformanceValidator.requireValid(updated)
        return if (updated == performance) performance else updated
    }

    /** Applies a batch of (controller, value) pairs in order. */
    fun applyAll(
        performance: Performance,
        messages: List<Pair<Int, Int>>,
    ): Performance = messages.fold(performance) { current, (controller, value) ->
        apply(current, controller, value)
    }

    /** Utility for 8-bit style controller rounding when needed by UIs. */
    fun roundToCc(value: Float, minValue: Float, maxValue: Float): Int {
        require(value.isFinite()) { "value must be finite" }
        require(maxValue > minValue) { "maxValue must be greater than minValue" }
        val normalized = ((value - minValue) / (maxValue - minValue)).coerceIn(0.0f, 1.0f)
        return (normalized * 127.0f).roundToInt().coerceIn(0, 127)
    }

    /**
     * Quantized CC value that reproduces [value] through [binding]. Useful
     * when mirroring a parameter value back to a hardware controller.
     */
    fun ccValueFor(binding: MidiCcBinding, value: Float): Int {
        require(value.isFinite()) { "value must be finite" }
        require(binding.minValue <= binding.maxValue) {
            "MIDI CC binding minValue must be <= maxValue"
        }
        if (binding.maxValue == binding.minValue) return 0
        return roundToCc(value, binding.minValue, binding.maxValue)
    }
}

/**
 * Small stateful guard for MIDI CC feedback loops. When the app mirrors a
 * parameter change to a hardware controller it records the outgoing value;
 * the matching controller echo is then ignored instead of being re-applied.
 */
class MidiCcFeedbackGuard {
    private val outbound = mutableMapOf<Int, Int>()

    fun markOutbound(controller: Int, ccValue: Int) {
        require(controller in 0..127) {
            "MIDI CC controller must be in 0..127, got $controller"
        }
        require(ccValue in 0..127) {
            "MIDI CC value must be in 0..127, got $ccValue"
        }
        outbound[controller] = ccValue
    }

    /** Returns false when the incoming message is an echo of [markOutbound]. */
    fun consumeInbound(controller: Int, ccValue: Int): Boolean {
        require(controller in 0..127) {
            "MIDI CC controller must be in 0..127, got $controller"
        }
        require(ccValue in 0..127) {
            "MIDI CC value must be in 0..127, got $ccValue"
        }
        val expected = outbound[controller] ?: return true
        if (expected == ccValue) {
            outbound.remove(controller)
            return false
        }
        return true
    }

    /** Applies an inbound CC unless it is an echo or has no effect. */
    fun apply(performance: Performance, controller: Int, ccValue: Int): Performance {
        if (!consumeInbound(controller, ccValue)) return performance
        return MidiCcMapper.apply(performance, controller, ccValue)
    }

    fun clear() {
        outbound.clear()
    }
}
