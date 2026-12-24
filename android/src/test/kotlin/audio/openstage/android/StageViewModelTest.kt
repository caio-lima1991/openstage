// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android

import android.net.Uri
import audio.openstage.android.audio.StageAudioApi
import audio.openstage.android.audio.StageStatus
import audio.openstage.android.midi.MidiConnectionState
import audio.openstage.android.midi.MidiDeviceTracker
import audio.openstage.android.model.BuiltInPresets
import audio.openstage.android.storage.PresetStore
import audio.openstage.android.storage.SfzImportResult
import audio.openstage.android.storage.SfzInstrument
import audio.openstage.android.storage.SfzRepository
import audio.openstage.shared.model.Performance
import audio.openstage.shared.model.PerformanceLayout
import audio.openstage.shared.model.PerformanceValidator
import audio.openstage.shared.model.PresetBank
import audio.openstage.shared.model.SlotId
import audio.openstage.shared.native.StageParamMapper
import kotlinx.coroutines.ExperimentalCoroutinesApi
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class StageViewModelTest {

    @get:Rule
    val mainDispatcherRule = MainDispatcherRule()

    private class FakeStageAudioApi : StageAudioApi {
        var handle = 42L
        var createResult = 42L
        val created = mutableListOf<Pair<Int, Int>>()
        val params = mutableListOf<Triple<Long, Int, Float>>()
        val loadCalls = mutableListOf<Pair<Long, String>>()
        var loadResult = StageStatus.OK
        var startResult = StageStatus.OK
        var startCount = 0
        var stopCount = 0
        var destroyCount = 0
        var panicCount = 0
        var sampleRateValue = 48_000
        var framesPerBurstValue = 128
        var xRunsValue = 0

        override fun create(sampleRate: Int, maxFrames: Int): Long {
            created += sampleRate to maxFrames
            return createResult
        }

        override fun destroy(handle: Long) {
            destroyCount++
        }

        override fun start(handle: Long): Int {
            startCount++
            return startResult
        }

        override fun stop(handle: Long) {
            stopCount++
        }

        override fun reset(handle: Long) = Unit

        override fun setParam(handle: Long, paramId: Int, value: Float): Boolean {
            params += Triple(handle, paramId, value)
            return true
        }

        override fun loadSfz(handle: Long, sfzPath: String): Int {
            loadCalls += handle to sfzPath
            return loadResult
        }

        override fun xRunCount(handle: Long): Int = xRunsValue

        override fun sampleRate(handle: Long): Int = sampleRateValue

        override fun framesPerBurst(handle: Long): Int = framesPerBurstValue

        override fun panic(handle: Long) {
            panicCount++
        }

        override fun midiDeviceCount(handle: Long): Int = 0

        override fun midiSummary(handle: Long): String = ""
    }

    private class FakeSfzRepository : SfzRepository {
        var instruments = mutableListOf<SfzInstrument>()
        var importResult: SfzImportResult = SfzImportResult.Failure("not configured")

        override suspend fun listInstruments(): List<SfzInstrument> = instruments.toList()

        override suspend fun importDocument(uri: Uri): SfzImportResult = importResult

        override suspend fun importTree(uri: Uri): SfzImportResult = importResult
    }

    private class FakePresetStore : PresetStore {
        var bank = PresetBank()
        var storedPerformance: Performance? = null
        var saveCount = 0

        override fun loadBank(): PresetBank = bank

        override fun saveBank(bank: PresetBank) {
            this.bank = bank
        }

        override fun loadPerformance(): Performance? = storedPerformance

        override fun savePerformance(performance: Performance) {
            storedPerformance = performance
            saveCount++
        }
    }

    private class FakeMidiTracker : MidiDeviceTracker {
        var callback: ((MidiConnectionState) -> Unit)? = null
        var startedHandle: Long? = null
        var startCount = 0
        var stopCount = 0
        var lastPermission: Boolean? = null

        override fun start(engineHandle: Long, onState: (MidiConnectionState) -> Unit) {
            startCount++
            startedHandle = engineHandle
            callback = onState
        }

        override fun stop() {
            stopCount++
        }

        override fun setPermissionGranted(granted: Boolean) {
            lastPermission = granted
        }

        fun emit(state: MidiConnectionState) {
            callback?.invoke(state)
        }
    }

    private data class Fixture(
        val viewModel: StageViewModel,
        val audio: FakeStageAudioApi,
        val sfz: FakeSfzRepository,
        val store: FakePresetStore,
        val midi: FakeMidiTracker,
    )

    private fun fixture(
        configure: Fixture.() -> Unit = {},
    ): Fixture {
        val audio = FakeStageAudioApi()
        val sfz = FakeSfzRepository()
        val store = FakePresetStore()
        val midi = FakeMidiTracker()
        val viewModel = StageViewModel(
            audioApi = audio,
            sfzRepository = sfz,
            presetStore = store,
            midiTracker = midi,
            ioDispatcher = mainDispatcherRule.dispatcher,
        )
        val fixture = Fixture(viewModel, audio, sfz, store, midi)
        fixture.configure()
        return fixture
    }

    @Test
    fun init_createsEngineAndSendsCompleteDefaultPerformance() {
        val f = fixture()
        assertEquals(listOf(48_000 to 128), f.audio.created)
        assertEquals(42L, f.viewModel.uiState.value.audioHandle)
        val expected = StageParamMapper.parameterCalls(f.viewModel.uiState.value.performance)
        assertEquals(expected.map { it.first.toInt() }, f.audio.params.map { it.second })
        assertEquals(1.0f, f.audio.params.first { it.second == StageParamMapper.MASTER_GAIN.toInt() }.third)
        val notice = f.viewModel.uiState.value.sfzNotice
        assertNotNull(notice)
        assertTrue(notice!!.contains(".sfz"))
    }

    @Test
    fun selectPreset_appliesAllParametersThroughNativeSetParam() {
        val f = fixture()
        f.audio.params.clear()

        f.viewModel.selectPreset(BuiltInPresets.LAYER_PIANO_PAD)

        val preset = BuiltInPresets.presets().first { it.name == BuiltInPresets.LAYER_PIANO_PAD }
        val expected = StageParamMapper.parameterCalls(preset.performance)
        assertEquals(expected.map { it.first.toInt() }, f.audio.params.map { it.second })
        assertEquals(expected.map { it.second }, f.audio.params.map { it.third })

        val state = f.viewModel.uiState.value
        assertEquals(BuiltInPresets.LAYER_PIANO_PAD, state.selectedPresetName)
        assertTrue(state.performance.synth.enabled)
        assertFalse(state.performance.organ.enabled)
        assertEquals(-12.0f, state.performance.synth.volumeDb, 0.001f)
        assertEquals(preset.performance, f.store.storedPerformance)
    }

    @Test
    fun updatePerformance_sendsOnlyChangedParameterAndRejectsInvalidEdits() {
        val f = fixture()
        f.audio.params.clear()

        f.viewModel.updatePerformance { current ->
            current.copy(piano = current.piano.copy(volumeDb = -9.0f))
        }

        assertEquals(1, f.audio.params.size)
        val call = f.audio.params.single()
        assertEquals(StageParamMapper.SLOT_VOLUME_PIANO.toInt(), call.second)
        assertEquals(StageParamMapper.dbToLinearGain(-9.0f), call.third, 0.0001f)
        assertEquals(-9.0f, f.viewModel.uiState.value.performance.piano.volumeDb, 0.001f)

        f.audio.params.clear()
        val before = f.viewModel.uiState.value.performance
        f.viewModel.updatePerformance { current ->
            current.copy(synth = current.synth.copy(cutoffHz = 1.0f))
        }
        assertTrue(f.audio.params.isEmpty())
        assertEquals(before, f.viewModel.uiState.value.performance)
        assertNotNull(f.viewModel.uiState.value.statusMessage)
    }

    @Test
    fun selectLayout_appliesValidSplitAndLayerZones() {
        val f = fixture()
        f.audio.params.clear()

        f.viewModel.selectLayout(PerformanceLayout.SPLIT)
        var performance = f.viewModel.uiState.value.performance
        assertEquals(0, performance.piano.keyRangeLow)
        assertEquals(59, performance.piano.keyRangeHigh)
        assertEquals(60, performance.organ.keyRangeLow)
        assertEquals(127, performance.organ.keyRangeHigh)
        assertTrue(performance.piano.enabled)
        assertTrue(performance.organ.enabled)
        assertFalse(performance.synth.enabled)
        assertTrue(PerformanceValidator.isValid(performance))
        assertTrue(f.audio.params.any {
            it.second == StageParamMapper.SLOT_KEY_HIGH_PIANO.toInt() && it.third == 59f
        })

        f.viewModel.selectLayout(PerformanceLayout.LAYER)
        performance = f.viewModel.uiState.value.performance
        assertEquals(0, performance.piano.keyRangeLow)
        assertEquals(127, performance.piano.keyRangeHigh)
        assertEquals(0, performance.organ.keyRangeLow)
        assertEquals(127, performance.organ.keyRangeHigh)
        assertTrue(PerformanceValidator.isValid(performance))
    }

    @Test
    fun selectSfz_loadsOnWorkerApiAndReportsSuccessOrFailure() {
        val f = fixture()
        val instrument = SfzInstrument(
            displayName = "grand/piano.sfz",
            sfzPath = "/data/user/0/audio.openstage.android/files/sfz/grand/piano.sfz",
        )

        f.viewModel.selectSfz(instrument)

        assertEquals(instrument.sfzPath, f.viewModel.uiState.value.performance.piano.sfzPath)
        assertEquals(42L to instrument.sfzPath, f.audio.loadCalls.single())
        assertEquals(instrument.sfzPath, f.viewModel.uiState.value.sfzLoadedPath)
        assertNull(f.viewModel.uiState.value.sfzNotice)

        f.audio.loadResult = StageStatus.ERROR_IO
        val failing = SfzInstrument("broken.sfz", "/tmp/broken.sfz")
        f.viewModel.selectSfz(failing)
        assertNull(f.viewModel.uiState.value.sfzLoadedPath)
        val notice = f.viewModel.uiState.value.sfzNotice
        assertNotNull(notice)
        assertTrue(f.viewModel.uiState.value.sfzNoticeIsError)
        assertTrue(notice!!.contains("Falha ao carregar SFZ"))
    }

    @Test
    fun audioLifecycle_startsMidiTrackerAndRefreshesStatus() {
        val f = fixture()
        f.audio.xRunsValue = 7
        f.audio.sampleRateValue = 48_000
        f.audio.framesPerBurstValue = 96

        f.viewModel.onAudioStart()

        assertEquals(1, f.audio.startCount)
        assertEquals(1, f.midi.startCount)
        assertEquals(42L, f.midi.startedHandle)
        val started = f.viewModel.uiState.value
        assertTrue(started.audioRunning)
        assertEquals(48_000, started.sampleRate)
        assertEquals(96, started.framesPerBurst)
        assertEquals(7, started.xRuns)

        f.midi.emit(
            MidiConnectionState(
                permissionGranted = true,
                active = true,
                devices = listOf(
                    audio.openstage.android.midi.MidiDeviceStatus(1, "Keystation", "USB"),
                ),
                nativeDeviceCount = 1,
            ),
        )
        assertEquals("Keystation", f.viewModel.uiState.value.midi.devices.single().name)

        f.viewModel.onAudioStop()
        assertFalse(f.viewModel.uiState.value.audioRunning)
        assertEquals(1, f.audio.stopCount)
        assertEquals(1, f.midi.stopCount)
        assertFalse(f.viewModel.uiState.value.midi.active)
    }

    @Test
    fun midiPermissionResult_updatesStateAndTracker() {
        val f = fixture()

        f.viewModel.onMidiPermissionResult(false)
        assertFalse(f.viewModel.uiState.value.midi.permissionGranted)
        assertEquals(false, f.midi.lastPermission)
        assertNotNull(f.viewModel.uiState.value.midi.error)

        f.viewModel.onMidiPermissionResult(true)
        assertTrue(f.viewModel.uiState.value.midi.permissionGranted)
        assertEquals(true, f.midi.lastPermission)
    }

    @Test
    fun panic_callsNativePanicAndReportsStatus() {
        val f = fixture()
        f.viewModel.panic()
        assertEquals(1, f.audio.panicCount)
        assertTrue(f.viewModel.uiState.value.statusMessage!!.contains("Panic"))
    }

    @Test
    fun onAudioStop_persistsCurrentPerformance() {
        val f = fixture()
        f.viewModel.updatePerformance { current ->
            current.copy(organ = current.organ.copy(enabled = true))
        }
        f.viewModel.onAudioStart()
        f.viewModel.onAudioStop()
        assertEquals(f.viewModel.uiState.value.performance, f.store.storedPerformance)
        assertEquals(1, f.store.saveCount)
    }
}
