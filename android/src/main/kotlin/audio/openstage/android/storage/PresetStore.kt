// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android.storage

import android.content.Context
import audio.openstage.shared.json.PerformanceJson
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PresetBank
import audio.openstage.shared.model.PresetBankJson
import java.io.File
import java.io.IOException

interface PresetStore {
    fun loadBank(): PresetBank
    fun saveBank(bank: PresetBank)
    fun loadPerformance(): Performance?
    fun savePerformance(performance: Performance)
}

/**
 * Persists performance/preset data in deterministic JSON validated through
 * shared's PerformanceValidator (PerformanceJson/PresetBankJson validate on
 * both encode and decode).
 */
class AndroidPresetStore(context: Context) : PresetStore {
    private val directory = File(context.filesDir, "presets")
    private val bankFile = File(directory, "preset_bank.json")
    private val performanceFile = File(directory, "current_performance.json")

    override fun loadBank(): PresetBank {
        if (!bankFile.isFile) {
            return PresetBank()
        }
        return try {
            PresetBankJson.decode(bankFile.readText())
        } catch (_: Exception) {
            PresetBank()
        }
    }

    override fun saveBank(bank: PresetBank) {
        try {
            atomicWrite(bankFile, PresetBankJson.encode(bank))
        } catch (_: Exception) {
            // Validation/IO failure leaves the previous valid file untouched.
        }
    }

    override fun loadPerformance(): Performance? {
        if (!performanceFile.isFile) {
            return null
        }
        return try {
            PerformanceJson.decode(performanceFile.readText())
        } catch (_: Exception) {
            null
        }
    }

    override fun savePerformance(performance: Performance) {
        try {
            atomicWrite(performanceFile, PerformanceJson.encodePretty(performance))
        } catch (_: Exception) {
            // Keep old data if the in-memory performance is invalid or I/O fails.
        }
    }

    private fun atomicWrite(target: File, content: String) {
        target.parentFile?.let { parent ->
            if (!parent.exists() && !parent.mkdirs()) {
                throw IOException("Unable to create ${parent.absolutePath}")
            }
        }
        val temp = File(target.parentFile, "${target.name}.tmp")
        temp.writeText(content)
        if (!temp.renameTo(target)) {
            target.writeText(content)
            temp.delete()
        }
    }
}
