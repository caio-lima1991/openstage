// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.model

/** One domain validation failure tied to a dotted field path. */
data class DomainViolation(
    val path: String,
    val message: String,
)

/** Thrown when an invalid [Performance] crosses a domain boundary. */
class PerformanceValidationException(
    val violations: List<DomainViolation>,
) : IllegalArgumentException(
    "Invalid performance: " + violations.joinToString("; ") { "${it.path}: ${it.message}" },
)

/** Numeric limits mirroring the documented ranges in stage_dsp.h. */
object PerformanceLimits {
    const val SCHEMA_VERSION = 1
    const val MAX_NAME_LENGTH = 128
    const val KEY_MIN = 0
    const val KEY_MAX = 127
    const val MIN_TRANSPOSE = -24
    const val MAX_TRANSPOSE = 24
    const val MIN_VOLUME_DB = -120.0f
    const val MAX_VOLUME_DB = 12.0f
    const val MIN_EQ_DB = -18.0f
    const val MAX_EQ_DB = 18.0f
    const val MIN_CUTOFF_HZ = 20.0f
    const val MAX_CUTOFF_HZ = 20000.0f
    const val MIN_ATTACK_RELEASE_MS = 0.0f
    const val MAX_ATTACK_RELEASE_MS = 5000.0f
    const val MIN_MOD_RATE_HZ = 0.05f
    const val MAX_MOD_RATE_HZ = 10.0f
    const val MAX_SYNTH_LFO_RATE_HZ = 20.0f
    const val MIN_UNISON_VOICES = 1
    const val MAX_UNISON_VOICES = 4
    const val MAX_LFO_PITCH_SEMITONES = 12.0f
    const val MIN_DELAY_TIME_MS = 1.0f
    const val MAX_DELAY_TIME_MS = 2000.0f
    const val MAX_DELAY_FEEDBACK = 0.95f
    const val MIN_FX_MIX = 0.0f
    const val MAX_FX_MIX = 1.0f
    const val DRAWBAR_COUNT = 9
    const val MIN_DRAWBAR = 0
    const val MAX_DRAWBAR = 8
}

/** Deterministic domain validation for [Performance]. */
object PerformanceValidator {
    fun validate(performance: Performance): List<DomainViolation> {
        val errors = mutableListOf<DomainViolation>()
        fun fail(path: String, message: String) {
            errors += DomainViolation(path, message)
        }
        fun finiteRange(path: String, value: Float, min: Float, max: Float) {
            if (!value.isFinite()) {
                fail(path, "must be finite, got $value")
            } else if (value < min || value > max) {
                fail(path, "must be in $min..$max, got $value")
            }
        }
        fun intRange(path: String, value: Int, min: Int, max: Int) {
            if (value < min || value > max) {
                fail(path, "must be in $min..$max, got $value")
            }
        }
        fun keyRange(prefix: String, low: Int, high: Int) {
            intRange("$prefix.keyRangeLow", low, PerformanceLimits.KEY_MIN, PerformanceLimits.KEY_MAX)
            intRange("$prefix.keyRangeHigh", high, PerformanceLimits.KEY_MIN, PerformanceLimits.KEY_MAX)
            if (low in PerformanceLimits.KEY_MIN..PerformanceLimits.KEY_MAX &&
                high in PerformanceLimits.KEY_MIN..PerformanceLimits.KEY_MAX &&
                low > high
            ) {
                fail("$prefix.keyRange", "keyRangeLow $low must be <= keyRangeHigh $high")
            }
        }
        fun commonSlot(prefix: String, enabled: Boolean, volumeDb: Float, transpose: Int) {
            if (!enabled && volumeDb.isNaN()) {
                fail("$prefix.volumeDb", "must be finite, got $volumeDb")
            }
            finiteRange("$prefix.volumeDb", volumeDb, PerformanceLimits.MIN_VOLUME_DB, PerformanceLimits.MAX_VOLUME_DB)
            intRange("$prefix.transpose", transpose, PerformanceLimits.MIN_TRANSPOSE, PerformanceLimits.MAX_TRANSPOSE)
        }

        if (performance.schemaVersion != PerformanceLimits.SCHEMA_VERSION) {
            fail(
                "schemaVersion",
                "unsupported schema version ${performance.schemaVersion}; " +
                    "expected ${PerformanceLimits.SCHEMA_VERSION}",
            )
        }
        if (performance.name.isBlank()) {
            fail("name", "must not be blank")
        } else if (performance.name.length > PerformanceLimits.MAX_NAME_LENGTH) {
            fail("name", "must be at most ${PerformanceLimits.MAX_NAME_LENGTH} characters")
        }
        finiteRange(
            "masterGainDb",
            performance.masterGainDb,
            PerformanceLimits.MIN_VOLUME_DB,
            PerformanceLimits.MAX_VOLUME_DB,
        )

        // Piano slot.
        commonSlot(
            "piano",
            performance.piano.enabled,
            performance.piano.volumeDb,
            performance.piano.transpose,
        )
        keyRange(
            "piano",
            performance.piano.keyRangeLow,
            performance.piano.keyRangeHigh,
        )
        performance.piano.sfzPath?.let { path ->
            if (path.isBlank()) {
                fail("piano.sfzPath", "must not be blank when present")
            }
        }

        // Organ slot.
        commonSlot(
            "organ",
            performance.organ.enabled,
            performance.organ.volumeDb,
            performance.organ.transpose,
        )
        keyRange("organ", performance.organ.keyRangeLow, performance.organ.keyRangeHigh)
        if (performance.organ.drawbars.size != PerformanceLimits.DRAWBAR_COUNT) {
            fail(
                "organ.drawbars",
                "must contain ${PerformanceLimits.DRAWBAR_COUNT} drawbars, " +
                    "got ${performance.organ.drawbars.size}",
            )
        }
        performance.organ.drawbars.forEachIndexed { index, level ->
            intRange(
                "organ.drawbars[$index]",
                level,
                PerformanceLimits.MIN_DRAWBAR,
                PerformanceLimits.MAX_DRAWBAR,
            )
        }

        // Synth slot.
        commonSlot(
            "synth",
            performance.synth.enabled,
            performance.synth.volumeDb,
            performance.synth.transpose,
        )
        keyRange("synth", performance.synth.keyRangeLow, performance.synth.keyRangeHigh)
        finiteRange(
            "synth.cutoffHz",
            performance.synth.cutoffHz,
            PerformanceLimits.MIN_CUTOFF_HZ,
            PerformanceLimits.MAX_CUTOFF_HZ,
        )
        finiteRange(
            "synth.resonance",
            performance.synth.resonance,
            PerformanceLimits.MIN_FX_MIX,
            PerformanceLimits.MAX_FX_MIX,
        )
        finiteRange(
            "synth.attackMs",
            performance.synth.attackMs,
            PerformanceLimits.MIN_ATTACK_RELEASE_MS,
            PerformanceLimits.MAX_ATTACK_RELEASE_MS,
        )
        finiteRange(
            "synth.releaseMs",
            performance.synth.releaseMs,
            PerformanceLimits.MIN_ATTACK_RELEASE_MS,
            PerformanceLimits.MAX_ATTACK_RELEASE_MS,
        )
        val synth = performance.synth
        finiteRange("synth.osc2Mix", synth.osc2Mix, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange(
            "synth.osc2Semitones",
            synth.osc2Semitones,
            PerformanceLimits.MIN_TRANSPOSE.toFloat(),
            PerformanceLimits.MAX_TRANSPOSE.toFloat(),
        )
        intRange(
            "synth.unisonVoices",
            synth.unisonVoices,
            PerformanceLimits.MIN_UNISON_VOICES,
            PerformanceLimits.MAX_UNISON_VOICES,
        )
        finiteRange("synth.unisonDetune", synth.unisonDetune, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange("synth.filterEnvAmount", synth.filterEnvAmount, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange(
            "synth.filterEnvAttackMs",
            synth.filterEnvAttackMs,
            PerformanceLimits.MIN_ATTACK_RELEASE_MS,
            PerformanceLimits.MAX_ATTACK_RELEASE_MS,
        )
        finiteRange(
            "synth.filterEnvDecayMs",
            synth.filterEnvDecayMs,
            PerformanceLimits.MIN_ATTACK_RELEASE_MS,
            PerformanceLimits.MAX_ATTACK_RELEASE_MS,
        )
        finiteRange("synth.filterEnvSustain", synth.filterEnvSustain, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange(
            "synth.filterEnvReleaseMs",
            synth.filterEnvReleaseMs,
            PerformanceLimits.MIN_ATTACK_RELEASE_MS,
            PerformanceLimits.MAX_ATTACK_RELEASE_MS,
        )
        finiteRange("synth.drive", synth.drive, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange("synth.velocitySensitivity", synth.velocitySensitivity, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange(
            "synth.lfoRateHz",
            synth.lfoRateHz,
            PerformanceLimits.MIN_MOD_RATE_HZ,
            PerformanceLimits.MAX_SYNTH_LFO_RATE_HZ,
        )
        finiteRange(
            "synth.lfoPitchSemitones",
            synth.lfoPitchSemitones,
            PerformanceLimits.MIN_FX_MIX,
            PerformanceLimits.MAX_LFO_PITCH_SEMITONES,
        )
        finiteRange("synth.lfoCutoffDepth", synth.lfoCutoffDepth, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)

        // FX rack.
        val fx = performance.fx
        finiteRange("fx.eq.lowDb", fx.eq.lowDb, PerformanceLimits.MIN_EQ_DB, PerformanceLimits.MAX_EQ_DB)
        finiteRange("fx.eq.midDb", fx.eq.midDb, PerformanceLimits.MIN_EQ_DB, PerformanceLimits.MAX_EQ_DB)
        finiteRange("fx.eq.highDb", fx.eq.highDb, PerformanceLimits.MIN_EQ_DB, PerformanceLimits.MAX_EQ_DB)
        finiteRange("fx.drive.drive", fx.drive.drive, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange("fx.drive.mix", fx.drive.mix, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange(
            "fx.mod.rateHz",
            fx.mod.rateHz,
            PerformanceLimits.MIN_MOD_RATE_HZ,
            PerformanceLimits.MAX_MOD_RATE_HZ,
        )
        finiteRange("fx.mod.depth", fx.mod.depth, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange("fx.mod.mix", fx.mod.mix, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange(
            "fx.delay.timeMs",
            fx.delay.timeMs,
            PerformanceLimits.MIN_DELAY_TIME_MS,
            PerformanceLimits.MAX_DELAY_TIME_MS,
        )
        finiteRange(
            "fx.delay.feedback",
            fx.delay.feedback,
            PerformanceLimits.MIN_FX_MIX,
            PerformanceLimits.MAX_DELAY_FEEDBACK,
        )
        finiteRange("fx.delay.mix", fx.delay.mix, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange("fx.reverb.roomSize", fx.reverb.roomSize, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange("fx.reverb.decay", fx.reverb.decay, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)
        finiteRange("fx.reverb.mix", fx.reverb.mix, PerformanceLimits.MIN_FX_MIX, PerformanceLimits.MAX_FX_MIX)

        // MIDI CC bindings.
        errors += MidiCcValidator.validate(performance.midiCc)
        return errors
    }

    fun isValid(performance: Performance): Boolean = validate(performance).isEmpty()

    fun requireValid(performance: Performance) {
        val violations = validate(performance)
        if (violations.isNotEmpty()) {
            throw PerformanceValidationException(violations)
        }
    }
}

fun Performance.validate(): List<DomainViolation> = PerformanceValidator.validate(this)

fun Performance.requireValid(): Performance {
    PerformanceValidator.requireValid(this)
    return this
}
