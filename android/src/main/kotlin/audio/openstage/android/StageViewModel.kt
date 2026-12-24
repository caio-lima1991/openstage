// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android

import android.net.Uri
import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.viewModelScope
import audio.openstage.android.audio.AudioConfig
import audio.openstage.android.audio.NativeStageAudioApi
import audio.openstage.android.audio.StageAudioApi
import audio.openstage.android.audio.StageStatus
import audio.openstage.android.midi.AndroidMidiDeviceTracker
import audio.openstage.android.midi.MidiConnectionState
import audio.openstage.android.midi.MidiDeviceTracker
import audio.openstage.android.model.BuiltInPresets
import audio.openstage.android.storage.AndroidPresetStore
import audio.openstage.android.storage.AndroidSfzRepository
import audio.openstage.android.storage.PresetStore
import audio.openstage.android.storage.SfzImportResult
import audio.openstage.android.storage.SfzInstrument
import audio.openstage.android.storage.SfzRepository
import audio.openstage.shared.model.DomainViolation
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PerformanceValidationException
import audio.openstage.shared.model.PerformanceValidator
import audio.openstage.shared.model.PerformanceLayout
import audio.openstage.shared.model.Preset
import audio.openstage.shared.model.PresetUtils
import audio.openstage.shared.model.SlotId
import audio.openstage.shared.model.SplitLayer
import audio.openstage.shared.native.StageParamMapper
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext

data class StageUiState(
    val performance: Performance = BuiltInPresets.defaultPerformance(),
    val presets: List<Preset> = emptyList(),
    val selectedPresetName: String? = null,
    val sfzInstruments: List<SfzInstrument> = emptyList(),
    val sfzLoadedPath: String? = null,
    val sfzNotice: String? = NO_SFZ_NOTICE,
    val sfzNoticeIsError: Boolean = false,
    val statusMessage: String? = null,
    val audioHandle: Long = 0L,
    val audioRunning: Boolean = false,
    val sampleRate: Int = 0,
    val framesPerBurst: Int = 0,
    val xRuns: Int = 0,
    val midi: MidiConnectionState = MidiConnectionState(),
) {
    companion object {
        const val NO_SFZ_NOTICE =
            "Nenhum arquivo .sfz carregado. Importe um SFZ para o slot Piano; " +
                "os slots Organ e Synth continuam disponíveis."
    }
}

/**
 * Stage control state. Owns no audio callbacks: every native call here is a
 * lifecycle/control operation; SFZ loading always runs on a worker dispatcher.
 */
class StageViewModel(
    private val audioApi: StageAudioApi,
    private val sfzRepository: SfzRepository,
    private val presetStore: PresetStore,
    private val midiTracker: MidiDeviceTracker,
    private val config: AudioConfig = AudioConfig(),
    private val ioDispatcher: CoroutineDispatcher = Dispatchers.IO,
) : ViewModel() {

    private val _uiState = MutableStateFlow(StageUiState())
    val uiState: StateFlow<StageUiState> = _uiState.asStateFlow()

    private var handle: Long = 0L
    private var lastSentParams: Map<UInt, Float> = emptyMap()
    private var loadedSfzPath: String? = null
    private val sfzLoadMutex = Mutex()
    private var destroyed = false

    init {
        val userBank = presetStore.loadBank()
        val bank = BuiltInPresets.mergeWithUserBank(userBank)
        val stored = presetStore.loadPerformance()
        val initial = stored
            ?.takeIf { PerformanceValidator.isValid(it) }
            ?: BuiltInPresets.defaultPerformance()
        val selected = bank.presets
            .firstOrNull { it.performance == initial }
            ?.name
        _uiState.value = StageUiState(
            performance = initial,
            presets = bank.presets,
            selectedPresetName = selected,
            sfzLoadedPath = null,
            sfzNotice = if (initial.piano.sfzPath.isNullOrBlank()) {
                StageUiState.NO_SFZ_NOTICE
            } else {
                "Carregando instrumento SFZ..."
            },
        )

        ensureEngine()
        applyPerformance(initial, full = true)
        initial.piano.sfzPath
            ?.takeIf { it.isNotBlank() }
            ?.let { path -> loadSfz(path) }
        loadInstruments()
    }

    private fun ensureEngine() {
        if (handle != 0L || destroyed) {
            return
        }
        try {
            handle = audioApi.create(config.sampleRate, config.maxFrames)
        } catch (error: Throwable) {
            handle = 0L
            _uiState.update {
                it.copy(
                    statusMessage = "Falha ao carregar o motor nativo: ${error.message ?: error::class.simpleName}",
                )
            }
            return
        }
        if (handle == 0L) {
            _uiState.update {
                it.copy(statusMessage = "Não foi possível criar o motor de áudio nativo.")
            }
            return
        }
        _uiState.update { it.copy(audioHandle = handle) }
    }

    private fun loadInstruments() {
        viewModelScope.launch {
            val instruments = withContext(ioDispatcher) {
                try {
                    sfzRepository.listInstruments()
                } catch (_: Exception) {
                    emptyList()
                }
            }
            if (instruments.isNotEmpty()) {
                _uiState.update { state ->
                    state.copy(
                        sfzInstruments = mergeInstruments(state.sfzInstruments, instruments),
                    )
                }
            }
        }
    }

    private fun mergeInstruments(
        existing: List<SfzInstrument>,
        incoming: List<SfzInstrument>,
    ): List<SfzInstrument> = (existing + incoming)
        .distinctBy { it.sfzPath }
        .sortedBy { it.displayName }

    /**
     * Sends a complete performance (when [full]) or only parameters whose
     * mapped value changed through nativeSetParam. No audio callback enters the
     * JVM; this runs on whichever control thread invoked the ViewModel method.
     */
    private fun applyPerformance(performance: Performance, full: Boolean) {
        val calls = StageParamMapper.parameterCalls(performance)
        val currentHandle = handle
        if (currentHandle != 0L) {
            val previous = lastSentParams
            for ((paramId, value) in calls) {
                if (!full && previous[paramId] == value) {
                    continue
                }
                try {
                    audioApi.setParam(currentHandle, paramId.toInt(), value)
                } catch (error: Throwable) {
                    _uiState.update {
                        it.copy(
                            statusMessage = "Falha ao aplicar parâmetro $paramId: ${error.message}",
                        )
                    }
                    return
                }
            }
        }
        lastSentParams = calls.toMap()
    }

    fun selectPreset(name: String) {
        val state = _uiState.value
        val preset = state.presets.firstOrNull { it.name == name } ?: return
        val loadedPath = state.performance.piano.sfzPath
        var performance = try {
            PresetUtils.apply(preset)
        } catch (error: PerformanceValidationException) {
            showValidationError(error.violations)
            return
        }
        // Applying a sound preset should not silently unload the instrument
        // the player imported in this session.
        if (performance.piano.sfzPath.isNullOrBlank() && !loadedPath.isNullOrBlank()) {
            performance = performance.copy(
                piano = performance.piano.copy(sfzPath = loadedPath),
            ).requireValidSafe() ?: return
        }
        commitPerformance(
            performance = performance,
            full = true,
            selectedPresetName = preset.name,
        )
        presetStore.savePerformance(performance)
        val sfz = performance.piano.sfzPath
        if (!sfz.isNullOrBlank() && sfz != loadedSfzPath) {
            loadSfz(sfz)
        }
    }

    fun selectLayout(layout: PerformanceLayout) {
        val current = _uiState.value.performance
        val enabled = SlotId.entries.filter { SplitLayer.isEnabled(current, it) }
        val updated = try {
            when (layout) {
                PerformanceLayout.LAYER -> {
                    val slots = if (enabled.size >= 2) {
                        enabled.toSet()
                    } else {
                        val withFallback = enabled.toMutableSet()
                        if (SlotId.PIANO !in withFallback) withFallback += SlotId.PIANO
                        if (withFallback.size < 2) withFallback += SlotId.SYNTH
                        withFallback
                    }
                    SplitLayer.applyLayer(
                        performance = current,
                        slots = slots,
                        keyLow = 0,
                        keyHigh = 127,
                        disableOtherSlots = true,
                    )
                }

                PerformanceLayout.SPLIT -> {
                    val ordered = (enabled + listOf(SlotId.PIANO, SlotId.ORGAN, SlotId.SYNTH))
                        .distinct()
                        .take(2)
                    val lower = if (ordered.contains(SlotId.PIANO)) {
                        SlotId.PIANO
                    } else {
                        ordered.first()
                    }
                    val upper = if (lower == SlotId.ORGAN) {
                        SlotId.PIANO
                    } else if (ordered.contains(SlotId.ORGAN)) {
                        SlotId.ORGAN
                    } else {
                        ordered.first { it != lower }
                    }
                    val lowerSlot = if (lower == SlotId.ORGAN) SlotId.PIANO else lower
                    val upperSlot = if (upper == lowerSlot) {
                        ordered.first { it != lowerSlot }
                    } else {
                        upper
                    }
                    SplitLayer.applyTwoWaySplit(
                        performance = current,
                        splitPoint = 59,
                        lowerSlot = lowerSlot,
                        upperSlot = upperSlot,
                        disableOtherSlots = true,
                    )
                }
            }
        } catch (error: PerformanceValidationException) {
            showValidationError(error.violations)
            return
        } catch (error: IllegalArgumentException) {
            _uiState.update { it.copy(statusMessage = error.message ?: "Layout inválido") }
            return
        }
        commitPerformance(updated, full = false)
    }

    /**
     * Applies an arbitrary validated edit to the current performance. Invalid
     * edits are rejected and reported rather than reaching the native engine.
     */
    fun updatePerformance(transform: (Performance) -> Performance) {
        val candidate = try {
            transform(_uiState.value.performance)
        } catch (error: PerformanceValidationException) {
            showValidationError(error.violations)
            return
        } catch (error: IllegalArgumentException) {
            _uiState.update { it.copy(statusMessage = error.message ?: "Valor inválido") }
            return
        }
        val validation = PerformanceValidator.validate(candidate)
        if (validation.isNotEmpty()) {
            showValidationError(validation)
            return
        }
        commitPerformance(candidate, full = false)
    }

    private fun Performance.requireValidSafe(): Performance? = try {
        PerformanceValidator.requireValid(this)
        this
    } catch (error: PerformanceValidationException) {
        showValidationError(error.violations)
        null
    }

    private fun commitPerformance(
        performance: Performance,
        full: Boolean,
        selectedPresetName: String? = detectPreset(performance),
    ) {
        val valid = performance.requireValidSafe() ?: return
        applyPerformance(valid, full)
        _uiState.update {
            it.copy(
                performance = valid,
                selectedPresetName = selectedPresetName,
                statusMessage = null,
            )
        }
    }

    private fun detectPreset(performance: Performance): String? =
        _uiState.value.presets
            .firstOrNull { it.performance == performance }
            ?.name

    private fun showValidationError(violations: List<DomainViolation>) {
        _uiState.update {
            it.copy(
                statusMessage = "Alteração inválida: " +
                    violations.joinToString("; ") { "${it.path}: ${it.message}" },
            )
        }
    }

    fun setMasterGainDb(value: Float) {
        updatePerformance { current ->
            current.copy(masterGainDb = value.coerceIn(-120.0f, 12.0f))
        }
    }

    fun setSlotEnabled(slot: SlotId, enabled: Boolean) {
        updatePerformance { performance ->
            when (slot) {
                SlotId.PIANO -> performance.copy(piano = performance.piano.copy(enabled = enabled))
                SlotId.ORGAN -> performance.copy(organ = performance.organ.copy(enabled = enabled))
                SlotId.SYNTH -> performance.copy(synth = performance.synth.copy(enabled = enabled))
            }
        }
    }

    fun setSlotVolumeDb(slot: SlotId, value: Float) {
        val db = value.coerceIn(-120.0f, 12.0f)
        updatePerformance { performance ->
            when (slot) {
                SlotId.PIANO -> performance.copy(piano = performance.piano.copy(volumeDb = db))
                SlotId.ORGAN -> performance.copy(organ = performance.organ.copy(volumeDb = db))
                SlotId.SYNTH -> performance.copy(synth = performance.synth.copy(volumeDb = db))
            }
        }
    }

    fun setSlotTranspose(slot: SlotId, semitones: Int) {
        val transpose = semitones.coerceIn(-24, 24)
        updatePerformance { performance ->
            when (slot) {
                SlotId.PIANO ->
                    performance.copy(piano = performance.piano.copy(transpose = transpose))

                SlotId.ORGAN ->
                    performance.copy(organ = performance.organ.copy(transpose = transpose))

                SlotId.SYNTH ->
                    performance.copy(synth = performance.synth.copy(transpose = transpose))
            }
        }
    }

    fun importSfzDocument(uri: Uri) {
        viewModelScope.launch {
            when (val result = sfzRepository.importDocument(uri)) {
                is SfzImportResult.Success -> onSfzImported(result.instruments)
                is SfzImportResult.Failure -> _uiState.update {
                    it.copy(
                        sfzNotice = result.message,
                        sfzNoticeIsError = true,
                    )
                }
            }
        }
    }

    fun importSfzTree(uri: Uri) {
        viewModelScope.launch {
            when (val result = sfzRepository.importTree(uri)) {
                is SfzImportResult.Success -> onSfzImported(result.instruments)
                is SfzImportResult.Failure -> _uiState.update {
                    it.copy(
                        sfzNotice = result.message,
                        sfzNoticeIsError = true,
                    )
                }
            }
        }
    }

    private fun onSfzImported(instruments: List<SfzInstrument>) {
        if (instruments.isEmpty()) {
            _uiState.update {
                it.copy(
                    sfzNotice = "Nenhum arquivo .sfz encontrado para importar.",
                    sfzNoticeIsError = true,
                )
            }
            return
        }
        _uiState.update { state ->
            state.copy(
                sfzInstruments = mergeInstruments(state.sfzInstruments, instruments),
                statusMessage = null,
            )
        }
        val current = _uiState.value.performance.piano.sfzPath
        if (current.isNullOrBlank()) {
            selectSfz(instruments.first())
        } else {
            _uiState.update {
                it.copy(
                    sfzNotice = "SFZ importado. Selecione o instrumento desejado.",
                    sfzNoticeIsError = false,
                )
            }
        }
    }

    fun selectSfz(instrument: SfzInstrument) {
        val updated = _uiState.value.performance.let { performance ->
            performance.copy(
                piano = performance.piano.copy(sfzPath = instrument.sfzPath),
            )
        }
        if (updated.requireValidSafe() == null) {
            return
        }
        commitPerformance(updated, full = false)
        _uiState.update {
            it.copy(
                sfzNotice = "Carregando ${instrument.displayName}...",
                sfzNoticeIsError = false,
            )
        }
        loadSfz(instrument.sfzPath)
    }

    fun selectSfzPath(path: String) {
        selectSfz(SfzInstrument(displayName = path.substringAfterLast('/'), sfzPath = path))
    }

    private fun loadSfz(path: String) {
        viewModelScope.launch {
            sfzLoadMutex.withLock {
                val currentHandle = handle
                if (currentHandle == 0L) {
                    _uiState.update {
                        it.copy(
                            sfzNotice = "Motor de áudio indisponível; SFZ não carregado.",
                            sfzNoticeIsError = true,
                        )
                    }
                    return@withLock
                }
                val result = withContext(ioDispatcher) {
                    try {
                        audioApi.loadSfz(currentHandle, path)
                    } catch (error: Throwable) {
                        _uiState.update {
                            it.copy(
                                statusMessage = "Falha nativa ao carregar SFZ: ${error.message}",
                            )
                        }
                        StageStatus.ERROR_IO
                    }
                }
                if (result == StageStatus.OK) {
                    loadedSfzPath = path
                    _uiState.update {
                        it.copy(
                            sfzLoadedPath = path,
                            sfzNotice = null,
                            sfzNoticeIsError = false,
                            statusMessage = null,
                        )
                    }
                } else {
                    loadedSfzPath = null
                    _uiState.update {
                        it.copy(
                            sfzLoadedPath = null,
                            sfzNotice = "Falha ao carregar SFZ \"$path\" (código $result). " +
                                "Verifique se o arquivo e as samples estão na pasta importada.",
                            sfzNoticeIsError = true,
                        )
                    }
                }
            }
        }
    }

    fun onAudioStart() {
        ensureEngine()
        val currentHandle = handle
        if (currentHandle == 0L) {
            return
        }
        if (_uiState.value.audioRunning) {
            refreshStatus()
            return
        }
        val result = try {
            audioApi.start(currentHandle)
        } catch (error: Throwable) {
            _uiState.update {
                it.copy(
                    audioRunning = false,
                    statusMessage = "Falha ao iniciar áudio: ${error.message}",
                )
            }
            return
        }
        if (result != StageStatus.OK) {
            _uiState.update {
                it.copy(
                    audioRunning = false,
                    statusMessage = "Falha ao abrir saída de áudio (código $result).",
                )
            }
            return
        }
        _uiState.update { it.copy(audioRunning = true, statusMessage = null) }
        refreshStatus()
        if (_uiState.value.sampleRate == 0) {
            _uiState.update {
                it.copy(sampleRate = config.sampleRate, framesPerBurst = config.maxFrames)
            }
        }
        startMidi(currentHandle)
    }

    fun onAudioStop() {
        if (_uiState.value.audioRunning) {
            refreshStatus()
        }
        midiTracker.stop()
        val currentHandle = handle
        if (currentHandle != 0L) {
            try {
                audioApi.stop(currentHandle)
            } catch (_: Throwable) {
            }
        }
        _uiState.update {
            it.copy(
                audioRunning = false,
                midi = it.midi.copy(active = false),
            )
        }
        val performance = _uiState.value.performance
        if (PerformanceValidator.isValid(performance)) {
            presetStore.savePerformance(performance)
        }
    }

    private fun startMidi(currentHandle: Long) {
        midiTracker.start(currentHandle) { midiState ->
            _uiState.update { it.copy(midi = midiState) }
        }
    }

    fun onMidiPermissionResult(granted: Boolean) {
        _uiState.update {
            it.copy(
                midi = it.midi.copy(
                    permissionGranted = granted,
                    error = if (granted) {
                        it.midi.error
                    } else {
                        "Permissão BLUETOOTH_CONNECT negada; MIDI BLE indisponível."
                    },
                ),
            )
        }
        midiTracker.setPermissionGranted(granted)
    }

    fun refreshStatus() {
        val currentHandle = handle
        if (currentHandle == 0L) {
            return
        }
        try {
            val xRuns = audioApi.xRunCount(currentHandle)
            val sampleRate = audioApi.sampleRate(currentHandle)
            val burst = audioApi.framesPerBurst(currentHandle)
            _uiState.update {
                it.copy(
                    xRuns = xRuns,
                    sampleRate = if (sampleRate > 0) sampleRate else it.sampleRate,
                    framesPerBurst = if (burst > 0) burst else it.framesPerBurst,
                )
            }
        } catch (_: Throwable) {
            // Status refresh is best-effort and must never kill the stage UI.
        }
    }

    fun panic() {
        val currentHandle = handle
        if (currentHandle != 0L) {
            try {
                audioApi.panic(currentHandle)
                _uiState.update { it.copy(statusMessage = "Panic: CC120/CC123 enviado.") }
            } catch (error: Throwable) {
                _uiState.update {
                    it.copy(statusMessage = "Falha ao enviar Panic: ${error.message}")
                }
            }
        }
    }

    fun dismissStatusMessage() {
        _uiState.update { it.copy(statusMessage = null) }
    }

    override fun onCleared() {
        destroyed = true
        val currentHandle = handle
        if (currentHandle != 0L) {
            try {
                audioApi.stop(currentHandle)
            } catch (_: Throwable) {
            }
            try {
                audioApi.destroy(currentHandle)
            } catch (_: Throwable) {
            }
        }
        midiTracker.stop()
        handle = 0L
        val performance = _uiState.value.performance
        if (PerformanceValidator.isValid(performance)) {
            presetStore.savePerformance(performance)
        }
        super.onCleared()
    }

    companion object {
        fun factory(application: android.app.Application): ViewModelProvider.Factory =
            object : ViewModelProvider.Factory {
                @Suppress("UNCHECKED_CAST")
                override fun <T : ViewModel> create(modelClass: Class<T>): T {
                    if (!modelClass.isAssignableFrom(StageViewModel::class.java)) {
                        throw IllegalArgumentException("Unknown ViewModel class ${modelClass.name}")
                    }
                    val viewModel = StageViewModel(
                        audioApi = NativeStageAudioApi(),
                        sfzRepository = AndroidSfzRepository(application),
                        presetStore = AndroidPresetStore(application),
                        midiTracker = AndroidMidiDeviceTracker(application),
                    )
                    return viewModel as T
                }
            }
    }
}
