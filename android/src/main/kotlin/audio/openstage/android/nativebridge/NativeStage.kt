// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android.nativebridge

import android.media.midi.MidiDevice

/**
 * Thin JNI declaration surface. Every method here is a control/lifecycle
 * operation called from Kotlin threads; the audio callback never re-enters the
 * JVM. `NativeStage` is loaded lazily on first use.
 */
internal object NativeStage {
    init {
        System.loadLibrary("openstage_jni")
    }

    external fun nativeCreate(sampleRate: Int, maxFrames: Int): Long
    external fun nativeDestroy(handle: Long)
    external fun nativeStart(handle: Long): Int
    external fun nativeStop(handle: Long)
    external fun nativeReset(handle: Long)
    external fun nativeSetParam(handle: Long, paramId: Int, value: Float): Boolean
    external fun nativeLoadSfz(handle: Long, sfzPath: String): Int
    external fun nativeGetXRunCount(handle: Long): Int
    external fun nativeGetSampleRate(handle: Long): Int
    external fun nativeGetFramesPerBurst(handle: Long): Int
    external fun nativeSetBufferFrames(handle: Long, frames: Int): Int
    external fun nativeGetBufferFrames(handle: Long): Int
    external fun nativeGetCallbackCount(handle: Long): Long
    external fun nativeGetLastCallbackUs(handle: Long): Long
    external fun nativeGetMaxCallbackUs(handle: Long): Long
    external fun nativeGetAudioApi(handle: Long): Int
    external fun nativeGetSharingMode(handle: Long): Int
    external fun nativeGetLastMidiCc(handle: Long): Long
    external fun nativePanic(handle: Long)
    external fun nativeAttachMidiDevice(
        handle: Long,
        deviceId: Int,
        midiDevice: MidiDevice,
        name: String,
    ): Int
    external fun nativeDetachMidiDevice(handle: Long, deviceId: Int): Int
    external fun nativeGetMidiDeviceCount(handle: Long): Int
    external fun nativeGetMidiPortCount(handle: Long): Int
    external fun nativeGetMidiSummary(handle: Long): String
}
