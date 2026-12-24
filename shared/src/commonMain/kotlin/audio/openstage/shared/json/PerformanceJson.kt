// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.shared.json

import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PerformanceValidator
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json

/**
 * Deterministic JSON codec for [Performance]. Field order follows the data
 * class declaration order, defaults are always emitted, unknown keys are
 * rejected and non-finite floats are refused by the JSON encoder.
 */
object PerformanceJson {
    val compact: Json = Json {
        encodeDefaults = true
        ignoreUnknownKeys = false
        isLenient = false
        allowSpecialFloatingPointValues = false
        coerceInputValues = false
    }

    val pretty: Json = Json {
        encodeDefaults = true
        ignoreUnknownKeys = false
        isLenient = false
        allowSpecialFloatingPointValues = false
        coerceInputValues = false
        prettyPrint = true
    }

    /** Validates and encodes [performance] as deterministic compact JSON. */
    fun encode(performance: Performance): String {
        PerformanceValidator.requireValid(performance)
        return compact.encodeToString(performance)
    }

    /** Validates and encodes [performance] as deterministic pretty JSON. */
    fun encodePretty(performance: Performance): String {
        PerformanceValidator.requireValid(performance)
        return pretty.encodeToString(performance)
    }

    /** Decodes and validates [json] into a domain-valid [Performance]. */
    fun decode(json: String): Performance {
        val performance = compact.decodeFromString<Performance>(json)
        PerformanceValidator.requireValid(performance)
        return performance
    }

    /** Decodes without applying semantic domain validation. */
    fun decodeUnvalidated(json: String): Performance =
        compact.decodeFromString<Performance>(json)
}
