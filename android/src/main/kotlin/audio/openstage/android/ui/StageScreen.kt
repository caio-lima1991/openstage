// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import audio.openstage.android.R
import audio.openstage.android.StageUiState
import audio.openstage.android.StageViewModel
import audio.openstage.android.audio.AudioBufferFrames
import audio.openstage.shared.model.DelaySettings
import audio.openstage.shared.model.DriveSettings
import audio.openstage.shared.model.EqSettings
import audio.openstage.shared.model.FxModType
import audio.openstage.shared.model.FxSettings
import audio.openstage.shared.model.LeslieSpeed
import audio.openstage.shared.model.MidiCcTarget
import audio.openstage.shared.model.ModSettings
import audio.openstage.shared.model.OrganSlot
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PerformanceLayout
import audio.openstage.shared.model.ReverbSettings
import audio.openstage.shared.model.SlotId
import audio.openstage.shared.model.SplitLayer
import audio.openstage.shared.model.SynthWaveform
import kotlinx.coroutines.delay
import java.util.Locale
import kotlin.math.roundToInt

@Composable
fun StageScreen(viewModel: StageViewModel) {
    val state by viewModel.uiState.collectAsStateWithLifecycle()
    val openSfzDocument = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) {
            viewModel.importSfzDocument(uri)
        }
    }
    val openSfzTree = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocumentTree(),
    ) { uri ->
        if (uri != null) {
            viewModel.importSfzTree(uri)
        }
    }

    var showAboutLicenses by remember { mutableStateOf(false) }

    LaunchedEffect(state.audioRunning) {
        while (state.audioRunning) {
            viewModel.refreshStatus()
            delay(500)
        }
    }

    Surface(
        modifier = Modifier.fillMaxSize(),
        color = MaterialTheme.colorScheme.background,
    ) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(6.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            StatusBar(
                state = state,
                viewModel = viewModel,
                onShowAboutLicenses = { showAboutLicenses = true },
            )

            state.sfzNotice?.let { notice ->
                NoticeRow(
                    text = notice,
                    isError = state.sfzNoticeIsError,
                )
            }
            state.statusMessage?.let { message ->
                NoticeRow(
                    text = message,
                    isError = true,
                    onDismiss = viewModel::dismissStatusMessage,
                )
            }

            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f),
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                PerformancePanel(
                    state = state,
                    viewModel = viewModel,
                    onImportDocument = { openSfzDocument.launch(arrayOf("*/*")) },
                    onImportFolder = { openSfzTree.launch(null) },
                    modifier = Modifier
                        .weight(0.95f)
                        .fillMaxHeight()
                        .verticalScroll(rememberScrollState()),
                )
                SlotsPanel(
                    state = state,
                    viewModel = viewModel,
                    modifier = Modifier
                        .weight(1.35f)
                        .fillMaxHeight()
                        .verticalScroll(rememberScrollState()),
                )
                FxPanel(
                    state = state,
                    viewModel = viewModel,
                    modifier = Modifier
                        .weight(1.25f)
                        .fillMaxHeight()
                        .verticalScroll(rememberScrollState()),
                )
            }
        }
    }

    if (showAboutLicenses) {
        AboutLicensesDialog(onDismiss = { showAboutLicenses = false })
    }
}

@Composable
private fun StatusBar(
    state: StageUiState,
    viewModel: StageViewModel,
    onShowAboutLicenses: () -> Unit,
) {
    Surface(
        color = MaterialTheme.colorScheme.surfaceVariant,
        shape = RoundedCornerShape(6.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
            verticalArrangement = Arrangement.spacedBy(2.dp),
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Image(
                    painter = painterResource(R.drawable.ic_openstage_logo),
                    contentDescription = "OpenStage",
                    modifier = Modifier
                        .size(24.dp)
                        .clip(RoundedCornerShape(4.dp)),
                )
                val midiText = when {
                    !state.midi.permissionGranted -> "MIDI: permissão Bluetooth negada"
                    state.midi.devices.isNotEmpty() -> "MIDI: " + state.midi.devices.joinToString(", ") {
                        "${it.kind} ${it.name}"
                    }

                    !state.midi.error.isNullOrBlank() -> "MIDI: ${state.midi.error}"
                    else -> "MIDI: aguardando dispositivo (USB/BLE/Virtual)"
                }
                Text(
                    text = midiText,
                    color = if (state.midi.devices.isNotEmpty()) {
                        MaterialTheme.colorScheme.tertiary
                    } else {
                        MaterialTheme.colorScheme.onSurfaceVariant
                    },
                    fontSize = 11.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                OutlinedButton(
                    onClick = onShowAboutLicenses,
                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 2.dp),
                    modifier = Modifier.heightIn(min = 28.dp),
                ) {
                    Text("Sobre e Licenças", fontSize = 10.sp)
                }
                Button(
                    onClick = viewModel::panic,
                    colors = ButtonDefaults.buttonColors(
                        containerColor = MaterialTheme.colorScheme.error,
                        contentColor = Color(0xFF240000),
                    ),
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 2.dp),
                    modifier = Modifier.heightIn(min = 28.dp),
                ) {
                    Text("Panic CC123", fontSize = 10.sp, fontWeight = FontWeight.Bold)
                }
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                Text(
                    text = "SR ${state.sampleRate} Hz · burst ${state.framesPerBurst} · xruns ${state.xRuns} · " +
                        "${state.audioApi}/${state.sharingMode} · cb ${state.callbackCount} · " +
                        "last ${state.lastCallbackUs} µs · max ${state.maxCallbackUs} µs",
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    fontSize = 10.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                Text(
                    text = "Buffer",
                    fontSize = 9.sp,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
                Box(modifier = Modifier.width(220.dp)) {
                    ChoiceRow(
                        options = AudioBufferFrames.OPTIONS.map { option ->
                            AudioBufferFrames.label(option) to (state.bufferFrames == option)
                        },
                        onSelect = { index ->
                            viewModel.setBufferFrames(AudioBufferFrames.OPTIONS[index])
                        },
                    )
                }
            }
        }
    }
}

@Composable
private fun AboutLicensesDialog(onDismiss: () -> Unit) {
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Sobre e Licenças") },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Text(
                    "OpenStage — aplicativo de palco e motor de áudio open source.",
                    fontSize = 12.sp,
                )
                Text(
                    "OpenStage (aplicativo, motor DSP, plugin LV2 e pontes Android): " +
                        "GPL-3.0-or-later.",
                    fontSize = 11.sp,
                )
                Text(
                    "setBfree (modelagem de órgão tonewheel, código embutido em third_party/setBfree): " +
                        "GPL-2.0-or-later (texto GPLv2 em third_party/setBfree/COPYING).",
                    fontSize = 11.sp,
                )
                Text(
                    "libsfizz 1.2.3 (reprodução de instrumentos SFZ): BSD-2-Clause " +
                        "(third_party/licenses/libsfizz-BSD-2-Clause.txt).",
                    fontSize = 11.sp,
                )
                Text(
                    "Oboe 1.11.2 (saída de áudio AAudio/OpenSL ES no Android): Apache-2.0 " +
                        "(third_party/licenses/Oboe-Apache-2.0.txt).",
                    fontSize = 11.sp,
                )
                Text(
                    "Acesso ao código-fonte: o código correspondente desta versão (tag v0.1.0), " +
                        "incluindo fontes, arquivos de build e os avisos de licenças, está " +
                        "disponível em https://openstage.audio/ e no repositório público do " +
                        "projeto, além do arquivo openstage-0.1.0-source.tar.gz anexado aos " +
                        "artefatos da release. Para obter uma cópia do código-fonte " +
                        "correspondente ou esclarecer dúvidas de licenciamento, contate " +
                        "maintainers@openstage.audio.",
                    fontSize = 11.sp,
                )
                Text(
                    "As licenças completas acompanham o repositório (LICENSE, " +
                        "third_party/setBfree/COPYING e third_party/licenses/).",
                    fontSize = 10.sp,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text("Fechar")
            }
        },
    )
}

@Composable
private fun NoticeRow(
    text: String,
    isError: Boolean,
    onDismiss: (() -> Unit)? = null,
) {
    val background = if (isError) {
        MaterialTheme.colorScheme.error.copy(alpha = 0.18f)
    } else {
        MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)
    }
    val foreground = if (isError) {
        MaterialTheme.colorScheme.error
    } else {
        MaterialTheme.colorScheme.primary
    }
    Surface(
        color = background,
        shape = RoundedCornerShape(6.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = text,
                color = foreground,
                fontSize = 11.sp,
                modifier = Modifier.weight(1f),
            )
            if (onDismiss != null) {
                TextButton(
                    onClick = onDismiss,
                    contentPadding = PaddingValues(horizontal = 6.dp, vertical = 0.dp),
                    modifier = Modifier.heightIn(min = 24.dp),
                ) {
                    Text("OK", fontSize = 10.sp)
                }
            }
        }
    }
}

@Composable
private fun PerformancePanel(
    state: StageUiState,
    viewModel: StageViewModel,
    onImportDocument: () -> Unit,
    onImportFolder: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val performance = state.performance
    Column(modifier = modifier, verticalArrangement = Arrangement.spacedBy(5.dp)) {
        SectionTitle("Performance")

        PanelCard {
            Text(
                "Presets",
                fontSize = 10.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            if (state.presets.isEmpty()) {
                Text(
                    "Nenhum preset disponível",
                    fontSize = 11.sp,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            state.presets.forEach { preset ->
                val selected = state.selectedPresetName == preset.name
                val shape = RoundedCornerShape(5.dp)
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(shape)
                        .background(
                            if (selected) {
                                MaterialTheme.colorScheme.primaryContainer
                            } else {
                                MaterialTheme.colorScheme.surfaceVariant
                            },
                        )
                        .border(
                            width = 1.dp,
                            color = if (selected) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.outline.copy(alpha = 0.4f)
                            },
                            shape = shape,
                        )
                        .clickable { viewModel.selectPreset(preset.name) }
                        .padding(horizontal = 7.dp, vertical = 5.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = preset.kind.name,
                        fontSize = 8.sp,
                        color = MaterialTheme.colorScheme.primary,
                        fontWeight = FontWeight.Bold,
                        modifier = Modifier.width(42.dp),
                    )
                    Text(
                        text = preset.name,
                        fontSize = 11.sp,
                        color = if (selected) {
                            MaterialTheme.colorScheme.onPrimaryContainer
                        } else {
                            MaterialTheme.colorScheme.onSurface
                        },
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
        }

        PanelCard {
            Text(
                "Layer / Split",
                fontSize = 10.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            ChoiceRow(
                options = listOf(
                    "Layer" to SplitLayer.isLayer(performance),
                    "Split" to SplitLayer.isSplit(performance),
                ),
                onSelect = { index ->
                    viewModel.selectLayout(
                        if (index == 0) PerformanceLayout.LAYER else PerformanceLayout.SPLIT,
                    )
                },
            )
            KeyZoneView(performance)
            SlotId.entries.forEach { slot ->
                val range = SplitLayer.rangeOf(performance, slot)
                val enabled = SplitLayer.isEnabled(performance, slot)
                Text(
                    text = "${slot.displayName}: ${range.low}..${range.high}" +
                        if (enabled) "" else " (off)",
                    fontSize = 9.sp,
                    color = if (enabled) {
                        slotColor(slot)
                    } else {
                        MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.6f)
                    },
                )
            }
        }

        PanelCard {
            Text(
                "Instrumento SFZ (slot Piano)",
                fontSize = 10.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            if (state.sfzInstruments.isNotEmpty()) {
                val selectedPath = state.sfzLoadedPath ?: performance.piano.sfzPath
                val selectedName = state.sfzInstruments
                    .firstOrNull { it.sfzPath == selectedPath }
                    ?.displayName
                    ?: selectedPath?.substringAfterLast('/')
                    ?: "Selecionar .sfz"
                StageDropdown(
                    label = "SFZ",
                    selectedText = selectedName,
                    items = state.sfzInstruments.map { instrument ->
                        instrument.displayName to { viewModel.selectSfz(instrument) }
                    },
                )
            } else {
                Text(
                    "Nenhum .sfz importado. Importe um arquivo ou uma pasta com samples.",
                    fontSize = 10.sp,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                OutlinedButton(
                    onClick = onImportDocument,
                    contentPadding = PaddingValues(horizontal = 6.dp, vertical = 2.dp),
                    modifier = Modifier.weight(1f).heightIn(min = 30.dp),
                ) {
                    Text("Importar .sfz", fontSize = 10.sp, maxLines = 1)
                }
                OutlinedButton(
                    onClick = onImportFolder,
                    contentPadding = PaddingValues(horizontal = 6.dp, vertical = 2.dp),
                    modifier = Modifier.weight(1f).heightIn(min = 30.dp),
                ) {
                    Text("Importar pasta", fontSize = 10.sp, maxLines = 1)
                }
            }
        }

        PanelCard {
            ParamSlider(
                label = "Master",
                value = performance.masterGainDb,
                range = -40f..12f,
                valueText = dbText(performance.masterGainDb),
                onChange = viewModel::setMasterGainDb,
            )
        }

        PanelCard {
            Text(
                "MIDI Learn",
                fontSize = 10.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            var learnTarget by remember { mutableStateOf(MidiCcTarget.MASTER_GAIN_DB) }
            val learning = state.midiLearnTarget != null
            StageDropdown(
                label = "Parâmetro",
                selectedText = state.midiLearnTarget?.parameterPath ?: learnTarget.parameterPath,
                items = MidiCcTarget.entries.map { target ->
                    target.parameterPath to {
                        learnTarget = target
                    }
                },
            )
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                if (learning) {
                    OutlinedButton(
                        onClick = viewModel::cancelMidiLearn,
                        contentPadding = PaddingValues(horizontal = 8.dp, vertical = 2.dp),
                        modifier = Modifier.weight(1f).heightIn(min = 30.dp),
                    ) {
                        Text("Cancelar", fontSize = 10.sp, maxLines = 1)
                    }
                } else {
                    Button(
                        onClick = { viewModel.beginMidiLearn(learnTarget) },
                        contentPadding = PaddingValues(horizontal = 8.dp, vertical = 2.dp),
                        modifier = Modifier.weight(1f).heightIn(min = 30.dp),
                    ) {
                        Text("Aprender CC", fontSize = 10.sp, maxLines = 1)
                    }
                }
            }
            if (learning) {
                Text(
                    "Mova o controlador MIDI desejado...",
                    fontSize = 9.sp,
                    color = MaterialTheme.colorScheme.primary,
                )
            }
            state.performance.midiCc.bindings.forEach { binding ->
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = "CC ${binding.controller} → ${binding.target.parameterPath}" +
                            if (binding.enabled) "" else " (off)",
                        fontSize = 9.sp,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f),
                    )
                    TextButton(
                        onClick = { viewModel.removeMidiCcBinding(binding.controller) },
                        contentPadding = PaddingValues(horizontal = 4.dp, vertical = 0.dp),
                        modifier = Modifier.heightIn(min = 24.dp),
                    ) {
                        Text("Remover", fontSize = 9.sp)
                    }
                }
            }
        }
    }
}

@Composable
private fun SlotsPanel(
    state: StageUiState,
    viewModel: StageViewModel,
    modifier: Modifier = Modifier,
) {
    val performance = state.performance
    Column(modifier = modifier, verticalArrangement = Arrangement.spacedBy(5.dp)) {
        SectionTitle("Slots")

        PanelCard {
            SlotHeader(
                title = "Piano (SFZ)",
                enabled = performance.piano.enabled,
                onEnabledChange = { viewModel.setSlotEnabled(SlotId.PIANO, it) },
            )
            ParamSlider(
                label = "Volume",
                value = performance.piano.volumeDb,
                range = -40f..12f,
                valueText = dbText(performance.piano.volumeDb),
                onChange = { viewModel.setSlotVolumeDb(SlotId.PIANO, it) },
            )
            IntParamSlider(
                label = "Transpose",
                value = performance.piano.transpose,
                range = -24..24,
                suffix = " st",
                onChange = { viewModel.setSlotTranspose(SlotId.PIANO, it) },
            )
            Text(
                text = "Teclas ${performance.piano.keyRangeLow}..${performance.piano.keyRangeHigh}" +
                    " · SFZ " + (performance.piano.sfzPath?.substringAfterLast('/') ?: "nenhum"),
                fontSize = 9.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }

        PanelCard {
            SlotHeader(
                title = "Organ (setBfree)",
                enabled = performance.organ.enabled,
                onEnabledChange = { viewModel.setSlotEnabled(SlotId.ORGAN, it) },
            )
            ParamSlider(
                label = "Volume",
                value = performance.organ.volumeDb,
                range = -40f..12f,
                valueText = dbText(performance.organ.volumeDb),
                onChange = { viewModel.setSlotVolumeDb(SlotId.ORGAN, it) },
            )
            IntParamSlider(
                label = "Transpose",
                value = performance.organ.transpose,
                range = -24..24,
                suffix = " st",
                onChange = { viewModel.setSlotTranspose(SlotId.ORGAN, it) },
            )
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    "Percussion",
                    fontSize = 10.sp,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.weight(1f),
                )
                Switch(
                    checked = performance.organ.percussionEnabled,
                    onCheckedChange = { enabled ->
                        viewModel.updatePerformance { current ->
                            current.copy(
                                organ = current.organ.copy(percussionEnabled = enabled),
                            )
                        }
                    },
                )
            }
            Text(
                "Leslie",
                fontSize = 10.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            ChoiceRow(
                options = listOf(
                    "Slow" to (performance.organ.leslieSpeed == LeslieSpeed.SLOW),
                    "Fast" to (performance.organ.leslieSpeed == LeslieSpeed.FAST),
                    "Stop" to (performance.organ.leslieSpeed == LeslieSpeed.STOP),
                ),
                onSelect = { index ->
                    val speed = when (index) {
                        0 -> LeslieSpeed.SLOW
                        1 -> LeslieSpeed.FAST
                        else -> LeslieSpeed.STOP
                    }
                    viewModel.updatePerformance { current ->
                        current.copy(organ = current.organ.copy(leslieSpeed = speed))
                    }
                },
            )
            DrawbarGrid(
                drawbars = performance.organ.drawbars,
                onDrawbarChange = { index, level ->
                    viewModel.updatePerformance { current ->
                        val updated = current.organ.drawbars.toMutableList()
                        updated[index] = level.coerceIn(0, 8)
                        current.copy(organ = current.organ.copy(drawbars = updated))
                    }
                },
            )
        }

        PanelCard {
            SlotHeader(
                title = "Synth (PolyBLEP)",
                enabled = performance.synth.enabled,
                onEnabledChange = { viewModel.setSlotEnabled(SlotId.SYNTH, it) },
            )
            ParamSlider(
                label = "Volume",
                value = performance.synth.volumeDb,
                range = -40f..12f,
                valueText = dbText(performance.synth.volumeDb),
                onChange = { viewModel.setSlotVolumeDb(SlotId.SYNTH, it) },
            )
            IntParamSlider(
                label = "Transpose",
                value = performance.synth.transpose,
                range = -24..24,
                suffix = " st",
                onChange = { viewModel.setSlotTranspose(SlotId.SYNTH, it) },
            )
            Text(
                "Waveform",
                fontSize = 10.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            ChoiceRow(
                options = SynthWaveform.entries.map { waveform ->
                    waveform.displayName() to (performance.synth.waveform == waveform)
                },
                onSelect = { index ->
                    val waveform = SynthWaveform.entries[index]
                    viewModel.updatePerformance { current ->
                        current.copy(synth = current.synth.copy(waveform = waveform))
                    }
                },
            )
            ParamSlider(
                label = "Cutoff",
                value = performance.synth.cutoffHz,
                range = 20f..20000f,
                valueText = hzText(performance.synth.cutoffHz),
                onChange = { value ->
                    viewModel.updatePerformance { current ->
                        current.copy(synth = current.synth.copy(cutoffHz = value))
                    }
                },
            )
            ParamSlider(
                label = "Resonance",
                value = performance.synth.resonance,
                range = 0f..1f,
                valueText = percentText(performance.synth.resonance),
                onChange = { value ->
                    viewModel.updatePerformance { current ->
                        current.copy(synth = current.synth.copy(resonance = value))
                    }
                },
            )
            NextFractionSlider(
                label = "Attack",
                value = performance.synth.attackMs,
                max = 5000f,
                onChange = { value ->
                    viewModel.updatePerformance { current ->
                        current.copy(synth = current.synth.copy(attackMs = value))
                    }
                },
            )
            NextFractionSlider(
                label = "Release",
                value = performance.synth.releaseMs,
                max = 5000f,
                onChange = { value ->
                    viewModel.updatePerformance { current ->
                        current.copy(synth = current.synth.copy(releaseMs = value))
                    }
                },
            )
        }
    }
}

@Composable
private fun NextFractionSlider(
    label: String,
    value: Float,
    max: Float,
    onChange: (Float) -> Unit,
) {
    ParamSlider(
        label = label,
        value = value,
        range = 0f..max,
        valueText = msText(value),
        onChange = onChange,
    )
}

@Composable
private fun FxPanel(
    state: StageUiState,
    viewModel: StageViewModel,
    modifier: Modifier = Modifier,
) {
    val fx = state.performance.fx
    Column(modifier = modifier, verticalArrangement = Arrangement.spacedBy(5.dp)) {
        SectionTitle("FX Rack")

        PanelCard {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    "Global bypass (ativado = processa FX)",
                    fontSize = 10.sp,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.weight(1f),
                )
                Switch(
                    checked = fx.enabled,
                    onCheckedChange = { enabled ->
                        updateFx(viewModel) { copy(enabled = enabled) }
                    },
                )
            }
        }

        PanelCard {
            FxHeader(
                title = "EQ 3 bandas",
                enabled = fx.eq.enabled,
                onEnabledChange = { enabled ->
                    updateFx(viewModel) { copy(eq = eq.copy(enabled = enabled)) }
                },
            )
            ParamSlider(
                label = "Low",
                value = fx.eq.lowDb,
                range = -18f..18f,
                valueText = dbText(fx.eq.lowDb),
                onChange = { value ->
                    updateFx(viewModel) { copy(eq = eq.copy(lowDb = value)) }
                },
            )
            ParamSlider(
                label = "Mid",
                value = fx.eq.midDb,
                range = -18f..18f,
                valueText = dbText(fx.eq.midDb),
                onChange = { value ->
                    updateFx(viewModel) { copy(eq = eq.copy(midDb = value)) }
                },
            )
            ParamSlider(
                label = "High",
                value = fx.eq.highDb,
                range = -18f..18f,
                valueText = dbText(fx.eq.highDb),
                onChange = { value ->
                    updateFx(viewModel) { copy(eq = eq.copy(highDb = value)) }
                },
            )
        }

        PanelCard {
            FxHeader(
                title = "Drive",
                enabled = fx.drive.enabled,
                onEnabledChange = { enabled ->
                    updateFx(viewModel) { copy(drive = drive.copy(enabled = enabled)) }
                },
            )
            ParamSlider(
                label = "Drive",
                value = fx.drive.drive,
                range = 0f..1f,
                valueText = percentText(fx.drive.drive),
                onChange = { value ->
                    updateFx(viewModel) { copy(drive = drive.copy(drive = value)) }
                },
            )
            ParamSlider(
                label = "Mix",
                value = fx.drive.mix,
                range = 0f..1f,
                valueText = percentText(fx.drive.mix),
                onChange = { value ->
                    updateFx(viewModel) { copy(drive = drive.copy(mix = value)) }
                },
            )
        }

        PanelCard {
            FxHeader(
                title = "Modulation",
                enabled = fx.mod.enabled,
                onEnabledChange = { enabled ->
                    updateFx(viewModel) { copy(mod = mod.copy(enabled = enabled)) }
                },
            )
            ChoiceRow(
                options = FxModType.entries.map { type ->
                    type.displayName() to (fx.mod.type == type)
                },
                onSelect = { index ->
                    val type = FxModType.entries[index]
                    updateFx(viewModel) { copy(mod = mod.copy(type = type)) }
                },
            )
            ParamSlider(
                label = "Rate",
                value = fx.mod.rateHz,
                range = 0.05f..10f,
                valueText = rateText(fx.mod.rateHz),
                onChange = { value ->
                    updateFx(viewModel) { copy(mod = mod.copy(rateHz = value)) }
                },
            )
            ParamSlider(
                label = "Depth",
                value = fx.mod.depth,
                range = 0f..1f,
                valueText = percentText(fx.mod.depth),
                onChange = { value ->
                    updateFx(viewModel) { copy(mod = mod.copy(depth = value)) }
                },
            )
            ParamSlider(
                label = "Mix",
                value = fx.mod.mix,
                range = 0f..1f,
                valueText = percentText(fx.mod.mix),
                onChange = { value ->
                    updateFx(viewModel) { copy(mod = mod.copy(mix = value)) }
                },
            )
        }

        PanelCard {
            FxHeader(
                title = "Delay",
                enabled = fx.delay.enabled,
                onEnabledChange = { enabled ->
                    updateFx(viewModel) { copy(delay = delay.copy(enabled = enabled)) }
                },
            )
            ParamSlider(
                label = "Time",
                value = fx.delay.timeMs,
                range = 1f..2000f,
                valueText = msText(fx.delay.timeMs),
                onChange = { value ->
                    updateFx(viewModel) { copy(delay = delay.copy(timeMs = value)) }
                },
            )
            ParamSlider(
                label = "Feedback",
                value = fx.delay.feedback,
                range = 0f..0.95f,
                valueText = percentText(fx.delay.feedback),
                onChange = { value ->
                    updateFx(viewModel) { copy(delay = delay.copy(feedback = value)) }
                },
            )
            ParamSlider(
                label = "Mix",
                value = fx.delay.mix,
                range = 0f..1f,
                valueText = percentText(fx.delay.mix),
                onChange = { value ->
                    updateFx(viewModel) { copy(delay = delay.copy(mix = value)) }
                },
            )
        }

        PanelCard {
            FxHeader(
                title = "Reverb",
                enabled = fx.reverb.enabled,
                onEnabledChange = { enabled ->
                    updateFx(viewModel) { copy(reverb = reverb.copy(enabled = enabled)) }
                },
            )
            ParamSlider(
                label = "Room",
                value = fx.reverb.roomSize,
                range = 0f..1f,
                valueText = percentText(fx.reverb.roomSize),
                onChange = { value ->
                    updateFx(viewModel) { copy(reverb = reverb.copy(roomSize = value)) }
                },
            )
            ParamSlider(
                label = "Decay",
                value = fx.reverb.decay,
                range = 0f..1f,
                valueText = percentText(fx.reverb.decay),
                onChange = { value ->
                    updateFx(viewModel) { copy(reverb = reverb.copy(decay = value)) }
                },
            )
            ParamSlider(
                label = "Mix",
                value = fx.reverb.mix,
                range = 0f..1f,
                valueText = percentText(fx.reverb.mix),
                onChange = { value ->
                    updateFx(viewModel) { copy(reverb = reverb.copy(mix = value)) }
                },
            )
        }
    }
}

private fun updateFx(
    viewModel: StageViewModel,
    transform: FxSettings.() -> FxSettings,
) {
    viewModel.updatePerformance { current ->
        current.copy(fx = current.fx.transform())
    }
}

@Composable
private fun SlotHeader(
    title: String,
    enabled: Boolean,
    onEnabledChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = title,
            fontSize = 12.sp,
            fontWeight = FontWeight.Bold,
            color = MaterialTheme.colorScheme.onSurface,
            modifier = Modifier.weight(1f),
        )
        Switch(checked = enabled, onCheckedChange = onEnabledChange)
    }
}

@Composable
private fun FxHeader(
    title: String,
    enabled: Boolean,
    onEnabledChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = title,
            fontSize = 11.sp,
            fontWeight = FontWeight.SemiBold,
            color = MaterialTheme.colorScheme.onSurface,
            modifier = Modifier.weight(1f),
        )
        Switch(checked = enabled, onCheckedChange = onEnabledChange)
    }
}

@Composable
private fun DrawbarGrid(
    drawbars: List<Int>,
    onDrawbarChange: (Int, Int) -> Unit,
) {
    val labels = listOf("16'", "5⅓'", "8'", "4'", "2⅔'", "2'", "1⅗'", "1⅓'", "1'")
    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
        for (row in 0 until 3) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                for (column in 0 until 3) {
                    val index = row * 3 + column
                    val level = drawbars.getOrElse(index) { 0 }
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            text = "${labels[index]} $level",
                            fontSize = 8.sp,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        Slider(
                            value = level.toFloat(),
                            onValueChange = { onDrawbarChange(index, it.roundToInt()) },
                            valueRange = 0f..8f,
                            steps = 7,
                            modifier = Modifier.fillMaxWidth().height(26.dp),
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun KeyZoneView(performance: Performance) {
    val background = MaterialTheme.colorScheme.surfaceVariant
    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .height(32.dp),
    ) {
        val laneHeight = size.height / 3f
        val gap = 2.dp.toPx()
        val radius = CornerRadius(2.dp.toPx(), 2.dp.toPx())
        SlotId.entries.forEachIndexed { index, slot ->
            val range = SplitLayer.rangeOf(performance, slot)
            val enabled = SplitLayer.isEnabled(performance, slot)
            val y = index * laneHeight
            drawRoundRect(
                color = background,
                topLeft = Offset(0f, y),
                size = Size(size.width, (laneHeight - gap).coerceAtLeast(1f)),
                cornerRadius = radius,
            )
            val x1 = (range.low / 127f) * size.width
            val x2 = ((range.high + 1) / 128f) * size.width
            val width = (x2 - x1).coerceAtLeast(2.dp.toPx())
            val color = slotColor(slot).copy(alpha = if (enabled) 1f else 0.22f)
            drawRoundRect(
                color = color,
                topLeft = Offset(x1.coerceIn(0f, size.width), y),
                size = Size(width.coerceAtMost(size.width - x1.coerceIn(0f, size.width)), laneHeight - gap),
                cornerRadius = radius,
            )
        }
    }
}

@Composable
private fun SectionTitle(text: String) {
    Text(
        text = text.uppercase(Locale.US),
        fontSize = 11.sp,
        fontWeight = FontWeight.Bold,
        color = MaterialTheme.colorScheme.primary,
    )
}

@Composable
private fun PanelCard(
    modifier: Modifier = Modifier,
    content: @Composable ColumnScope.() -> Unit,
) {
    Surface(
        color = MaterialTheme.colorScheme.surface,
        shape = RoundedCornerShape(8.dp),
        modifier = modifier.fillMaxWidth(),
    ) {
        Column(
            modifier = Modifier.padding(8.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp),
            content = content,
        )
    }
}

@Composable
private fun ChoiceRow(
    options: List<Pair<String, Boolean>>,
    onSelect: (Int) -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState()),
        horizontalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        options.forEachIndexed { index, (label, selected) ->
            val shape = RoundedCornerShape(5.dp)
            Box(
                modifier = Modifier
                    .clip(shape)
                    .background(
                        if (selected) {
                            MaterialTheme.colorScheme.primary
                        } else {
                            MaterialTheme.colorScheme.surfaceVariant
                        },
                    )
                    .border(
                        width = 1.dp,
                        color = if (selected) {
                            MaterialTheme.colorScheme.primary
                        } else {
                            MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)
                        },
                        shape = shape,
                    )
                    .clickable { onSelect(index) }
                    .padding(horizontal = 8.dp, vertical = 4.dp),
            ) {
                Text(
                    text = label,
                    fontSize = 10.sp,
                    color = if (selected) {
                        MaterialTheme.colorScheme.onPrimary
                    } else {
                        MaterialTheme.colorScheme.onSurface
                    },
                    maxLines = 1,
                )
            }
        }
    }
}

@Composable
private fun StageDropdown(
    label: String,
    selectedText: String,
    items: List<Pair<String, () -> Unit>>,
) {
    var expanded by remember { mutableStateOf(false) }
    Box(modifier = Modifier.fillMaxWidth()) {
        OutlinedButton(
            onClick = { expanded = true },
            contentPadding = PaddingValues(horizontal = 8.dp, vertical = 3.dp),
            modifier = Modifier.fillMaxWidth().heightIn(min = 32.dp),
        ) {
            Text(
                text = "$label: $selectedText",
                fontSize = 10.sp,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
            )
            Spacer(Modifier.width(4.dp))
            Text("▾", fontSize = 10.sp)
        }
        DropdownMenu(
            expanded = expanded,
            onDismissRequest = { expanded = false },
        ) {
            items.forEach { (text, action) ->
                DropdownMenuItem(
                    text = {
                        Text(
                            text = text,
                            fontSize = 11.sp,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    },
                    onClick = {
                        expanded = false
                        action()
                    },
                )
            }
        }
    }
}

@Composable
private fun ParamSlider(
    label: String,
    value: Float,
    range: ClosedFloatingPointRange<Float>,
    onChange: (Float) -> Unit,
    modifier: Modifier = Modifier,
    steps: Int = 0,
    valueText: String = formatFloat(value),
) {
    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = label,
                fontSize = 10.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                modifier = Modifier.weight(1f),
            )
            Text(
                text = valueText,
                fontSize = 10.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
            )
        }
        Slider(
            value = value.coerceIn(range.start, range.endInclusive),
            onValueChange = onChange,
            valueRange = range,
            steps = steps,
            modifier = Modifier.fillMaxWidth().height(28.dp),
        )
    }
}

@Composable
private fun IntParamSlider(
    label: String,
    value: Int,
    range: IntRange,
    suffix: String,
    onChange: (Int) -> Unit,
) {
    ParamSlider(
        label = label,
        value = value.toFloat(),
        range = range.first.toFloat()..range.last.toFloat(),
        steps = (range.last - range.first - 1).coerceAtLeast(0),
        valueText = "$value$suffix",
        onChange = { onChange(it.roundToInt().coerceIn(range)) },
    )
}

private fun slotColor(slot: SlotId): Color = when (slot) {
    SlotId.PIANO -> Color(0xFFFF8A1C)
    SlotId.ORGAN -> Color(0xFFFFB454)
    SlotId.SYNTH -> Color(0xFFE8EDF2)
}

private fun SynthWaveform.displayName(): String = when (this) {
    SynthWaveform.SINE -> "Sine"
    SynthWaveform.SAW -> "Saw"
    SynthWaveform.SQUARE -> "Square"
    SynthWaveform.TRIANGLE -> "Triangle"
}

private fun FxModType.displayName(): String = when (this) {
    FxModType.CHORUS -> "Chorus"
    FxModType.TREMOLO -> "Tremolo"
    FxModType.PHASER -> "Phaser"
}

private fun formatFloat(value: Float): String =
    String.format(Locale.US, "%.2f", value)

private fun dbText(value: Float): String =
    String.format(Locale.US, "%.1f dB", value)

private fun msText(value: Float): String =
    String.format(Locale.US, "%.0f ms", value)

private fun hzText(value: Float): String =
    if (value >= 1000f) {
        String.format(Locale.US, "%.1f kHz", value / 1000f)
    } else {
        String.format(Locale.US, "%.0f Hz", value)
    }

private fun percentText(value: Float): String =
    String.format(Locale.US, "%.0f%%", value * 100f)

private fun rateText(value: Float): String =
    String.format(Locale.US, "%.2f Hz", value)
