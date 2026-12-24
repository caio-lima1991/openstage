// SPDX-License-Identifier: GPL-3.0-or-later
@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package audio.openstage.shared.native

import audio.openstage.shared.cinterop.stage_create
import audio.openstage.shared.cinterop.stage_destroy
import audio.openstage.shared.cinterop.stage_load_sfz
import audio.openstage.shared.cinterop.stage_process
import audio.openstage.shared.cinterop.stage_push_midi
import audio.openstage.shared.cinterop.stage_reset
import audio.openstage.shared.cinterop.stage_set_param
import cnames.structs.StageEngine
import kotlinx.cinterop.CPointer
import kotlinx.cinterop.UByteVar
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.reinterpret
import kotlinx.cinterop.usePinned

/**
 * Thin RAII wrapper around the opaque C `StageEngine` handle from
 * openstage/stage_dsp.h. The handle is always destroyed by [close].
 */
class NativeStageEngine private constructor(
    private var handle: CPointer<StageEngine>?,
) : AutoCloseable {
    val isClosed: Boolean get() = handle == null

    private fun requireHandle(): CPointer<StageEngine> =
        handle ?: throw IllegalStateException("StageEngine is already destroyed")

    /** Calls stage_set_param; returns false for unknown ids / non-finite values / full queue. */
    fun setParam(paramId: UInt, value: Float): Boolean =
        stage_set_param(requireHandle(), paramId, value)

    /** Requests a reset of voices, envelopes, smoothers and FX state. */
    fun reset() {
        stage_reset(requireHandle())
    }

    /** Pushes a complete 1..3 byte MIDI channel message into the lock-free queue. */
    fun pushMidi(frameOffset: Int, data: ByteArray): Boolean {
        require(frameOffset >= 0) { "frameOffset must be >= 0, got $frameOffset" }
        require(data.size in 1..3) { "MIDI message must contain 1..3 bytes, got ${data.size}" }
        val handle = requireHandle()
        return data.usePinned { pinned ->
            stage_push_midi(
                handle,
                frameOffset.toUInt(),
                pinned.addressOf(0).reinterpret<UByteVar>(),
                data.size.toUInt(),
            )
        }
    }

    /** Renders into two equal-length stereo buffers. */
    fun process(left: FloatArray, right: FloatArray) {
        require(left.size == right.size) {
            "left and right buffers must have the same length"
        }
        if (left.isEmpty()) return
        val handle = requireHandle()
        left.usePinned { leftPinned ->
            right.usePinned { rightPinned ->
                stage_process(
                    handle,
                    leftPinned.addressOf(0),
                    rightPinned.addressOf(0),
                    left.size.toUInt(),
                )
            }
        }
    }

    /** Loads an SFZ instrument into STAGE_SLOT_PIANO (control thread only). */
    fun loadSfz(path: String): Int {
        val handle = requireHandle()
        return stage_load_sfz(handle, path)
    }

    override fun close() {
        val current = handle ?: return
        handle = null
        stage_destroy(current)
    }

    companion object {
        const val DEFAULT_SAMPLE_RATE: Double = 48_000.0
        const val DEFAULT_MAX_BLOCK_SIZE: Int = 256

        fun create(
            sampleRate: Double = DEFAULT_SAMPLE_RATE,
            maxBlockSize: Int = DEFAULT_MAX_BLOCK_SIZE,
        ): NativeStageEngine {
            require(sampleRate.isFinite() && sampleRate > 0.0) {
                "sampleRate must be finite and > 0, got $sampleRate"
            }
            require(sampleRate <= 1_000_000.0) {
                "sampleRate must be <= 1_000_000, got $sampleRate"
            }
            require(maxBlockSize in 1..65_536) {
                "maxBlockSize must be in 1..65536, got $maxBlockSize"
            }
            val pointer = stage_create(sampleRate, maxBlockSize.toUInt())
                ?: throw IllegalStateException(
                    "stage_create($sampleRate, $maxBlockSize) returned NULL",
                )
            return NativeStageEngine(pointer)
        }
    }
}
