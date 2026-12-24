// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android.audio

import audio.openstage.android.nativebridge.NativeStage

/** Status codes mirrored from `stage_dsp.h`. */
object StageStatus {
    const val OK = 0
    const val ERROR_INVALID_ARGUMENT = -1
    const val ERROR_NOT_IMPLEMENTED = -2
    const val ERROR_QUEUE_FULL = -3
    const val ERROR_IO = -4
}

data class AudioConfig(
    val sampleRate: Int = 48_000,
    val maxFrames: Int = 128,
)

/**
 * Testable control surface over the native Oboe/AMidi engine. Only lifecycle,
 * parameter and status operations live here; audio rendering stays native.
 */
interface StageAudioApi {
    fun create(sampleRate: Int, maxFrames: Int): Long
    fun destroy(handle: Long)
    fun start(handle: Long): Int
    fun stop(handle: Long)
    fun reset(handle: Long)
    fun setParam(handle: Long, paramId: Int, value: Float): Boolean
    fun loadSfz(handle: Long, sfzPath: String): Int
    fun xRunCount(handle: Long): Int
    fun sampleRate(handle: Long): Int
    fun framesPerBurst(handle: Long): Int
    fun panic(handle: Long)
    fun midiDeviceCount(handle: Long): Int
    fun midiSummary(handle: Long): String
}

class NativeStageAudioApi : StageAudioApi {
    override fun create(sampleRate: Int, maxFrames: Int): Long =
        NativeStage.nativeCreate(sampleRate, maxFrames)

    override fun destroy(handle: Long) = NativeStage.nativeDestroy(handle)
    override fun start(handle: Long): Int = NativeStage.nativeStart(handle)
    override fun stop(handle: Long) = NativeStage.nativeStop(handle)
    override fun reset(handle: Long) = NativeStage.nativeReset(handle)

    override fun setParam(handle: Long, paramId: Int, value: Float): Boolean =
        NativeStage.nativeSetParam(handle, paramId, value)

    override fun loadSfz(handle: Long, sfzPath: String): Int =
        NativeStage.nativeLoadSfz(handle, sfzPath)

    override fun xRunCount(handle: Long): Int =
        NativeStage.nativeGetXRunCount(handle)

    override fun sampleRate(handle: Long): Int =
        NativeStage.nativeGetSampleRate(handle)

    override fun framesPerBurst(handle: Long): Int =
        NativeStage.nativeGetFramesPerBurst(handle)

    override fun panic(handle: Long) = NativeStage.nativePanic(handle)

    override fun midiDeviceCount(handle: Long): Int =
        NativeStage.nativeGetMidiDeviceCount(handle)

    override fun midiSummary(handle: Long): String =
        NativeStage.nativeGetMidiSummary(handle)
}

/** Android MIDI device bridge used by [Audio.openstage.android.midi.AndroidMidiDeviceTracker]. */
interface StageMidiNativeApi {
    fun attachMidiDevice(
        handle: Long,
        deviceId: Int,
        device: android.media.midi.MidiDevice,
        name: String,
    ): Int

    fun detachMidiDevice(handle: Long, deviceId: Int): Int
}

object NativeStageMidiApi : StageMidiNativeApi {
    override fun attachMidiDevice(
        handle: Long,
        deviceId: Int,
        device: android.media.midi.MidiDevice,
        name: String,
    ): Int = NativeStage.nativeAttachMidiDevice(handle, deviceId, device, name)

    override fun detachMidiDevice(handle: Long, deviceId: Int): Int =
        NativeStage.nativeDetachMidiDevice(handle, deviceId)
}
