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
) {
    MASTER_GAIN_DB("masterGainDb", -120.0f, 12.0f, "dB"),
    PIANO_VOLUME_DB("piano.volumeDb", -120.0f, 12.0f, "dB"),
    ORGAN_VOLUME_DB("organ.volumeDb", -120.0f, 12.0f, "dB"),
    SYNTH_VOLUME_DB("synth.volumeDb", -120.0f, 12.0f, "dB"),
    FX_DRIVE("fx.drive.drive", 0.0f, 1.0f, "normalized"),
    FX_DELAY_MIX("fx.delay.mix", 0.0f, 1.0f, "normalized"),
    FX_REVERB_MIX("fx.reverb.mix", 0.0f, 1.0f, "normalized"),
    FX_MOD_RATE_HZ("fx.mod.rateHz", 0.05f, 10.0f, "Hz"),
    ;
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
    fun bindingFor(controller: Int): MidiCcBinding? =
        bindings.firstOrNull { it.enabled && it.controller == controller }
}

object MidiCcValidator {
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
        map.bindings.forEachIndexed { index, binding ->
            errors += validate(binding, "$path.bindings[$index]")
        }
        val duplicates = map.bindings
            .groupBy { it.controller }
            .filter { (_, values) -> values.size > 1 }
            .keys
            .sorted()
        for (controller in duplicates) {
            errors += DomainViolation(
                path,
                "controller $controller is mapped more than once",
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

    /** Maps a raw 7-bit CC value through a binding to its target range. */
    fun mapValue(binding: MidiCcBinding, ccValue: Int): Float {
        val normalized = normalize(ccValue)
        val value = binding.minValue + (binding.maxValue - binding.minValue) * normalized
        return value.coerceIn(binding.target.minValue, binding.target.maxValue)
    }

    /**
     * Applies a CC message to a copy of [performance].  Messages without an
     * enabled binding or with an unknown target leave the performance intact.
     */
    fun apply(performance: Performance, controller: Int, ccValue: Int): Performance {
        require(controller in 0..127) {
            "MIDI CC controller must be in 0..127, got $controller"
        }
        val binding = performance.midiCc.bindingFor(controller) ?: return performance
        val mapped = mapValue(binding, ccValue)
        val updated = when (binding.target) {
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
        }
        PerformanceValidator.requireValid(updated)
        return updated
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
}
