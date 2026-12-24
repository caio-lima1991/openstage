// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android.storage

import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.util.Locale

data class SfzInstrument(
    val displayName: String,
    val sfzPath: String,
)

sealed interface SfzImportResult {
    data class Success(val instruments: List<SfzInstrument>) : SfzImportResult
    data class Failure(val message: String) : SfzImportResult
}

interface SfzRepository {
    suspend fun listInstruments(): List<SfzInstrument>
    suspend fun importDocument(uri: Uri): SfzImportResult
    suspend fun importTree(uri: Uri): SfzImportResult
}

internal fun sanitizeSegment(raw: String): String {
    val cleaned = raw.replace('\\', '/')
        .substringAfterLast('/')
        .replace("\u0000", "")
        .replace(Regex("[^A-Za-z0-9._()\\[\\] -]"), "_")
        .trim()
        .trim('.')
    return if (cleaned.isEmpty() || cleaned == "." || cleaned == "..") {
        "sfz"
    } else {
        cleaned.take(160)
    }
}

/**
 * Copies SAF documents/trees into app-private storage so libsfizz can open
 * SFZ and sample files through ordinary filesystem paths instead of content
 * descriptors (sfizz performs its own path resolution and streaming).
 */
class AndroidSfzRepository(private val context: Context) : SfzRepository {
    private val rootDir = File(context.filesDir, "sfz")
    private val indexFile = File(context.filesDir, "sfz_index.txt")

    override suspend fun listInstruments(): List<SfzInstrument> =
        withContext(Dispatchers.IO) {
            val indexed = readIndex().filter { File(it.sfzPath).isFile }
            if (indexed.isNotEmpty()) {
                return@withContext indexed
            }
            val discovered = scanRoot()
            if (discovered.isNotEmpty()) {
                writeIndex(discovered)
            }
            discovered
        }

    override suspend fun importDocument(uri: Uri): SfzImportResult =
        withContext(Dispatchers.IO) {
            try {
                takeReadPermission(uri)
                val single = DocumentFile.fromSingleUri(context, uri)
                val rawName = single?.name ?: uri.lastPathSegment ?: "instrument.sfz"
                val name = sanitizeSegment(rawName)
                if (!name.lowercase(Locale.ROOT).endsWith(".sfz")) {
                    return@withContext SfzImportResult.Failure(
                        "Selecione um arquivo com extensão .sfz.",
                    )
                }
                val targetDir = File(rootDir, "file-${stableId(uri.toString())}").apply {
                    deleteRecursively()
                    mkdirs()
                }
                val target = File(targetDir, name)
                val input = context.contentResolver.openInputStream(uri)
                    ?: return@withContext SfzImportResult.Failure(
                        "Não foi possível abrir o arquivo selecionado.",
                    )
                input.use { source ->
                    target.outputStream().buffered().use { destination ->
                        source.copyTo(destination)
                    }
                }
                val instrument = SfzInstrument(
                    displayName = target.relativeTo(rootDir).path,
                    sfzPath = target.absolutePath,
                )
                remember(listOf(instrument))
                SfzImportResult.Success(listOf(instrument))
            } catch (error: SecurityException) {
                SfzImportResult.Failure(
                    "Permissão de leitura negada para o documento selecionado.",
                )
            } catch (error: IOException) {
                SfzImportResult.Failure(
                    "Falha ao copiar o SFZ: ${error.message ?: "erro de I/O"}",
                )
            } catch (error: RuntimeException) {
                SfzImportResult.Failure(
                    "Falha ao importar o SFZ: ${error.message ?: "erro inesperado"}",
                )
            }
        }

    override suspend fun importTree(uri: Uri): SfzImportResult =
        withContext(Dispatchers.IO) {
            try {
                takeReadPermission(uri)
                val tree = DocumentFile.fromTreeUri(context, uri)
                    ?: return@withContext SfzImportResult.Failure(
                        "Não foi possível acessar a pasta selecionada.",
                    )
                val folderName = sanitizeSegment(tree.name ?: "sfz-folder")
                val targetDir = File(
                    rootDir,
                    "$folderName-${stableId(uri.toString())}",
                )
                if (targetDir.exists()) {
                    targetDir.deleteRecursively()
                }
                if (!targetDir.mkdirs()) {
                    return@withContext SfzImportResult.Failure(
                        "Não foi possível criar o diretório local para o SFZ.",
                    )
                }
                var copiedFiles = 0
                copyDocumentTree(tree, targetDir) { copiedFiles++ }
                val sfzFiles = targetDir.walkTopDown()
                    .filter { it.isFile && it.extension.equals("sfz", ignoreCase = true) }
                    .sortedBy { it.relativeTo(targetDir).path }
                    .map { file ->
                        SfzInstrument(
                            displayName = file.relativeTo(rootDir).path,
                            sfzPath = file.absolutePath,
                        )
                    }
                    .toList()
                if (sfzFiles.isEmpty()) {
                    targetDir.deleteRecursively()
                    return@withContext SfzImportResult.Failure(
                        "Nenhum arquivo .sfz foi encontrado na pasta selecionada.",
                    )
                }
                remember(sfzFiles)
                SfzImportResult.Success(sfzFiles)
            } catch (error: SecurityException) {
                SfzImportResult.Failure(
                    "Permissão de leitura negada para a pasta selecionada.",
                )
            } catch (error: IOException) {
                SfzImportResult.Failure(
                    "Falha ao copiar a pasta SFZ: ${error.message ?: "erro de I/O"}",
                )
            } catch (error: RuntimeException) {
                SfzImportResult.Failure(
                    "Falha ao importar a pasta SFZ: ${error.message ?: "erro inesperado"}",
                )
            }
        }

    private fun takeReadPermission(uri: Uri) {
        try {
            context.contentResolver.takePersistableUriPermission(
                uri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION,
            )
        } catch (_: SecurityException) {
            // Some providers (e.g. certain downloads) do not offer persistable
            // grants. We copy immediately, so this is not fatal.
        }
    }

    private fun stableId(value: String): String =
        value.hashCode().toUInt().toString(16).padStart(8, '0')

    private fun copyDocumentTree(
        document: DocumentFile,
        targetDir: File,
        onFileCopied: () -> Unit,
    ) {
        if (!document.isDirectory) {
            return
        }
        val children = document.listFiles()
        for (child in children) {
            val rawName = child.name ?: continue
            val name = sanitizeSegment(rawName)
            val target = File(targetDir, name)
            if (child.isDirectory) {
                if (target.mkdirs() || target.isDirectory) {
                    copyDocumentTree(child, target, onFileCopied)
                }
            } else if (child.isFile) {
                try {
                    val input = context.contentResolver.openInputStream(child.uri)
                        ?: continue
                    input.use { source ->
                        target.outputStream().buffered().use { destination ->
                            source.copyTo(destination)
                        }
                    }
                    onFileCopied()
                } catch (_: IOException) {
                    // Skip unreadable sidecar files rather than failing the
                    // whole instrument folder.
                }
            }
        }
    }

    private fun remember(newInstruments: List<SfzInstrument>) {
        val merged = (readIndex() + newInstruments)
            .filter { File(it.sfzPath).isFile }
            .distinctBy { it.sfzPath }
            .sortedBy { it.displayName }
        writeIndex(merged)
    }

    private fun readIndex(): List<SfzInstrument> {
        if (!indexFile.isFile) {
            return emptyList()
        }
        return try {
            indexFile.readLines()
                .map { it.trim() }
                .filter { it.isNotEmpty() }
                .map { path ->
                    val file = File(path)
                    SfzInstrument(
                        displayName = if (file.startsWith(rootDir)) {
                            file.relativeTo(rootDir).path
                        } else {
                            file.name
                        },
                        sfzPath = path,
                    )
                }
        } catch (_: IOException) {
            emptyList()
        }
    }

    private fun writeIndex(instruments: List<SfzInstrument>) {
        try {
            indexFile.parentFile?.mkdirs()
            val temp = File(indexFile.parentFile, "${indexFile.name}.tmp")
            temp.writeText(instruments.joinToString("\n") { it.sfzPath })
            if (!temp.renameTo(indexFile)) {
                indexFile.writeText(temp.readText())
                temp.delete()
            }
        } catch (_: IOException) {
            // Index persistence is an optimization; listInstruments can
            // rebuild it by scanning rootDir.
        }
    }

    private fun scanRoot(): List<SfzInstrument> {
        if (!rootDir.isDirectory) {
            return emptyList()
        }
        return rootDir.walkTopDown()
            .filter { it.isFile && it.extension.equals("sfz", ignoreCase = true) }
            .sortedBy { it.absolutePath }
            .map { file ->
                SfzInstrument(
                    displayName = file.relativeTo(rootDir).path,
                    sfzPath = file.absolutePath,
                )
            }
            .toList()
    }
}
