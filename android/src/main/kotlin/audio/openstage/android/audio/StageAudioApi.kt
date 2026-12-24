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
    /** Pre-allocated maximum block size passed to stage_create(). */
    val maxFrames: Int = 512,
    /** Requested Oboe data callback size; 0 means automatic. */
    val bufferFrames: Int = 128,
)

/** Native telemetry enum values shared with audio_engine.cpp. */
object StageAudioApiKind {
    const val UNKNOWN = 0
    const val AAUDIO = 1
    const val OPENSL_ES = 2

    fun label(value: Int): String = when (value) {
        AAUDIO -> "AAudio"
        OPENSL_ES -> "OpenSLES"
        else -> "—"
    }
}

object StageSharingMode {
    const val UNKNOWN = 0
    const val EXCLUSIVE = 1
    const val SHARED = 2

    fun label(value: Int): String = when (value) {
        EXCLUSIVE -> "Exclusive"
        SHARED -> "Shared"
        else -> "—"
    }
}

object AudioBufferFrames {
    const val AUTO = 0
    val OPTIONS: List<Int> = listOf(AUTO, 128, 256, 512)

    fun label(frames: Int): String = if (frames <= 0) "Auto" else frames.toString()

    fun isAllowed(frames: Int, maxFrames: Int): Boolean =
        frames == AUTO || (frames in 16..maxFrames && frames in OPTIONS)
}

/** Last channel MIDI CC observed by the audio callback. */
data class MidiCcSample(
    val controller: Int,
    val value: Int,
    val sequence: Long,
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
    fun setBufferFrames(handle: Long, frames: Int): Int
    fun bufferFrames(handle: Long): Int
    fun callbackCount(handle: Long): Long
    fun lastCallbackUs(handle: Long): Long
    fun maxCallbackUs(handle: Long): Long
    fun audioApi(handle: Long): Int
    fun sharingMode(handle: Long): Int
    fun lastMidiCc(handle: Long): MidiCcSample?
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

    override fun setBufferFrames(handle: Long, frames: Int): Int =
        NativeStage.nativeSetBufferFrames(handle, frames)

    override fun bufferFrames(handle: Long): Int =
        NativeStage.nativeGetBufferFrames(handle)

    override fun callbackCount(handle: Long): Long =
        NativeStage.nativeGetCallbackCount(handle)

    override fun lastCallbackUs(handle: Long): Long =
        NativeStage.nativeGetLastCallbackUs(handle)

    override fun maxCallbackUs(handle: Long): Long =
        NativeStage.nativeGetMaxCallbackUs(handle)

    override fun audioApi(handle: Long): Int =
        NativeStage.nativeGetAudioApi(handle)

    override fun sharingMode(handle: Long): Int =
        NativeStage.nativeGetSharingMode(handle)

    override fun lastMidiCc(handle: Long): MidiCcSample? {
        val packed = NativeStage.nativeGetLastMidiCc(handle)
        val sequence = packed ushr 32
        if (sequence == 0L) return null
        return MidiCcSample(
            controller = ((packed ushr 8) and 0xFFL).toInt(),
            value = (packed and 0xFFL).toInt(),
            sequence = sequence,
        )
    }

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
