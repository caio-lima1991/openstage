/*
 * openstage — stage_dsp.h
 * Public C ABI for the openstage audio engine.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * This header is valid C11 and C++20. It intentionally exposes no STL
 * types, no exceptions, and no internal structures. StageEngine is opaque.
 */

#ifndef OPENSTAGE_STAGE_DSP_H
#define OPENSTAGE_STAGE_DSP_H

#include <stdint.h>

#ifndef __cplusplus
#include <stdbool.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define STAGE_ABI_VERSION 1

/* Shared-library visibility. */
#if defined(_WIN32)
#  if defined(OPENSTAGE_BUILD_SHARED)
#    define STAGE_API __declspec(dllexport)
#  elif defined(OPENSTAGE_USE_SHARED)
#    define STAGE_API __declspec(dllimport)
#  else
#    define STAGE_API
#  endif
#elif defined(__GNUC__) && (__GNUC__ >= 4)
#  define STAGE_API __attribute__((visibility("default")))
#else
#  define STAGE_API
#endif

/* Fixed instrument slots. The numeric values are part of the ABI. */
typedef enum StageSlotId {
    STAGE_SLOT_PIANO = 0,
    STAGE_SLOT_ORGAN = 1,
    STAGE_SLOT_SYNTH = 2,
    STAGE_SLOT_COUNT = 3
} StageSlotId;

/*
 * Parameter identifiers. Values are permanent ABI constants.
 *
 * Per-slot parameters are laid out in contiguous blocks whose base value
 * identifies the first slot (PIANO). The slot index is the difference
 * between the parameter id and the corresponding base.
 *
 * Ranges:
 *   master gain         0.0 .. 4.0 (linear, default 1.0)
 *   slot volume         0.0 .. 4.0 (linear, default 0.7)
 *   slot enable/mute    >= 0.5 means enabled
 *   key low/high        0 .. 127 (inclusive)
 *   transpose           -24 .. +24 semitones
 *   FX mixes/drive      0.0 .. 1.0
 *   organ/synth volume  -120 .. +12 dB (mapped to linear slot gain)
 *   organ drawbars      0 .. 8 (default upper manual 8,8,6,0,0,0,0,0,0)
 *   organ percussion    >= 0.5 means enabled
 *   organ Leslie speed  StageLeslieSpeed (default slow)
 *   synth waveform      StageSynthWaveform (0 .. 4)
 *   synth cutoff        20 .. 20000 Hz
 *   synth resonance     0.0 .. 1.0 (normalized)
 *   synth attack/release 0 .. 5000 ms
 *   synth osc2 waveform StageSynthWaveform (0 .. 4)
 *   synth osc2 mix      0.0 .. 1.0
 *   synth osc2 semitones -24 .. +24 (fractional for fine detune)
 *   synth unison voices 1 .. 4
 *   synth unison detune 0.0 .. 1.0 (spread up to +-25 cents)
 *   synth drive         0.0 .. 1.0
 *   synth filter env    amount 0.0 .. 1.0; ADSR times 0 .. 5000 ms;
 *                       sustain 0.0 .. 1.0
 *   synth velocity sens 0.0 .. 1.0
 *   synth LFO           rate 0.05 .. 20 Hz; pitch 0 .. 12 semitones;
 *                       cutoff depth 0.0 .. 1.0
 *   FX enable/bypass     >= 0.5 means enabled
 *   FX EQ gains          -18 .. +18 dB (default 0)
 *   FX drive/mix/depth   0.0 .. 1.0
 *   FX mod type          StageFxModType
 *   FX mod rate          0.05 .. 10 Hz
 *   FX delay time        1 .. 2000 ms
 *   FX delay feedback    0.0 .. 0.95
 *   FX reverb room/decay 0.0 .. 1.0
 */
typedef enum StageParamId {
    STAGE_PARAM_MASTER_GAIN = 0,
    STAGE_PARAM_MASTER_MUTE = 1,

    STAGE_PARAM_SLOT_VOLUME_BASE = 100,
    STAGE_PARAM_SLOT_VOLUME_PIANO = 100,
    STAGE_PARAM_SLOT_VOLUME_ORGAN = 101,
    STAGE_PARAM_SLOT_VOLUME_SYNTH = 102,

    STAGE_PARAM_SLOT_ENABLE_BASE = 110,
    STAGE_PARAM_SLOT_ENABLE_PIANO = 110,
    STAGE_PARAM_SLOT_ENABLE_ORGAN = 111,
    STAGE_PARAM_SLOT_ENABLE_SYNTH = 112,

    STAGE_PARAM_SLOT_KEY_LOW_BASE = 120,
    STAGE_PARAM_SLOT_KEY_LOW_PIANO = 120,
    STAGE_PARAM_SLOT_KEY_LOW_ORGAN = 121,
    STAGE_PARAM_SLOT_KEY_LOW_SYNTH = 122,

    STAGE_PARAM_SLOT_KEY_HIGH_BASE = 130,
    STAGE_PARAM_SLOT_KEY_HIGH_PIANO = 130,
    STAGE_PARAM_SLOT_KEY_HIGH_ORGAN = 131,
    STAGE_PARAM_SLOT_KEY_HIGH_SYNTH = 132,

    STAGE_PARAM_SLOT_TRANSPOSE_BASE = 140,
    STAGE_PARAM_SLOT_TRANSPOSE_PIANO = 140,
    STAGE_PARAM_SLOT_TRANSPOSE_ORGAN = 141,
    STAGE_PARAM_SLOT_TRANSPOSE_SYNTH = 142,

    STAGE_PARAM_FX_DRIVE = 200,
    STAGE_PARAM_FX_DELAY_MIX = 201,
    STAGE_PARAM_FX_REVERB_MIX = 202,
    STAGE_PARAM_FX_CHORUS_MIX = 203,
    STAGE_PARAM_FX_MOD_MIX = STAGE_PARAM_FX_CHORUS_MIX,

    STAGE_PARAM_FX_EQ_ENABLE = 204,
    STAGE_PARAM_FX_EQ_LOW_DB = 205,
    STAGE_PARAM_FX_EQ_MID_DB = 206,
    STAGE_PARAM_FX_EQ_HIGH_DB = 207,

    STAGE_PARAM_FX_DRIVE_ENABLE = 208,
    STAGE_PARAM_FX_DRIVE_MIX = 209,

    STAGE_PARAM_FX_MOD_ENABLE = 210,
    STAGE_PARAM_FX_CHORUS_ENABLE = STAGE_PARAM_FX_MOD_ENABLE,
    STAGE_PARAM_FX_MOD_TYPE = 211,
    STAGE_PARAM_FX_MOD_RATE_HZ = 212,
    STAGE_PARAM_FX_MOD_RATE = STAGE_PARAM_FX_MOD_RATE_HZ,
    STAGE_PARAM_FX_MOD_DEPTH = 213,

    STAGE_PARAM_FX_DELAY_ENABLE = 214,
    STAGE_PARAM_FX_DELAY_TIME_MS = 215,
    STAGE_PARAM_FX_DELAY_TIME = STAGE_PARAM_FX_DELAY_TIME_MS,
    STAGE_PARAM_FX_DELAY_FEEDBACK = 216,

    STAGE_PARAM_FX_REVERB_ENABLE = 217,
    STAGE_PARAM_FX_REVERB_ROOM_SIZE = 218,
    STAGE_PARAM_FX_REVERB_ROOM = STAGE_PARAM_FX_REVERB_ROOM_SIZE,
    STAGE_PARAM_FX_REVERB_DECAY = 219,

    /* Global FX rack bypass (>= 0.5 means enabled, default enabled). */
    STAGE_PARAM_FX_ENABLE = 220,

    /* Organ slot (setBfree tonewheel organ). */
    STAGE_PARAM_ORGAN_ENABLE = 300,
    STAGE_PARAM_ORGAN_VOLUME_DB = 301,
    STAGE_PARAM_ORGAN_TRANSPOSE = 302,
    STAGE_PARAM_ORGAN_KEY_LOW = 303,
    STAGE_PARAM_ORGAN_KEY_HIGH = 304,

    STAGE_PARAM_ORGAN_DRAWBAR_BASE = 305,
    STAGE_PARAM_ORGAN_DRAWBAR_0 = 305,
    STAGE_PARAM_ORGAN_DRAWBAR_1 = 306,
    STAGE_PARAM_ORGAN_DRAWBAR_2 = 307,
    STAGE_PARAM_ORGAN_DRAWBAR_3 = 308,
    STAGE_PARAM_ORGAN_DRAWBAR_4 = 309,
    STAGE_PARAM_ORGAN_DRAWBAR_5 = 310,
    STAGE_PARAM_ORGAN_DRAWBAR_6 = 311,
    STAGE_PARAM_ORGAN_DRAWBAR_7 = 312,
    STAGE_PARAM_ORGAN_DRAWBAR_8 = 313,
    STAGE_PARAM_ORGAN_PERCUSSION = 314,
    STAGE_PARAM_ORGAN_PERCUSSION_ENABLE = 314,
    STAGE_PARAM_ORGAN_LESLIE_SPEED = 315,

    /* Synth slot (built-in PolyBLEP subtractive synth). */
    STAGE_PARAM_SYNTH_ENABLE = 400,
    STAGE_PARAM_SYNTH_VOLUME_DB = 401,
    STAGE_PARAM_SYNTH_TRANSPOSE = 402,
    STAGE_PARAM_SYNTH_KEY_LOW = 403,
    STAGE_PARAM_SYNTH_KEY_HIGH = 404,
    STAGE_PARAM_SYNTH_WAVEFORM = 405,
    STAGE_PARAM_SYNTH_CUTOFF_HZ = 406,
    STAGE_PARAM_SYNTH_RESONANCE = 407,
    STAGE_PARAM_SYNTH_ATTACK_MS = 408,
    STAGE_PARAM_SYNTH_RELEASE_MS = 409,
    STAGE_PARAM_SYNTH_OSC2_WAVEFORM = 410,
    STAGE_PARAM_SYNTH_OSC2_MIX = 411,
    STAGE_PARAM_SYNTH_OSC2_SEMITONES = 412,
    STAGE_PARAM_SYNTH_UNISON_VOICES = 413,
    STAGE_PARAM_SYNTH_UNISON_DETUNE = 414,
    STAGE_PARAM_SYNTH_FILTER_ENV_AMOUNT = 415,
    STAGE_PARAM_SYNTH_FILTER_ENV_ATTACK_MS = 416,
    STAGE_PARAM_SYNTH_FILTER_ENV_DECAY_MS = 417,
    STAGE_PARAM_SYNTH_FILTER_ENV_SUSTAIN = 418,
    STAGE_PARAM_SYNTH_FILTER_ENV_RELEASE_MS = 419,
    STAGE_PARAM_SYNTH_DRIVE = 420,
    STAGE_PARAM_SYNTH_VELOCITY_SENS = 421,
    STAGE_PARAM_SYNTH_LFO_RATE_HZ = 422,
    STAGE_PARAM_SYNTH_LFO_PITCH_SEMITONES = 423,
    STAGE_PARAM_SYNTH_LFO_CUTOFF_DEPTH = 424,

    STAGE_PARAM_COUNT = 425
} StageParamId;

/* Organ Leslie speed control values (STAGE_PARAM_ORGAN_LESLIE_SPEED). */
typedef enum StageLeslieSpeed {
    STAGE_LESLIE_SPEED_SLOW = 0,
    STAGE_LESLIE_SPEED_FAST = 1,
    STAGE_LESLIE_SPEED_STOP = 2
} StageLeslieSpeed;

/* Synth oscillator waveform values (STAGE_PARAM_SYNTH_WAVEFORM). */
typedef enum StageSynthWaveform {
    STAGE_SYNTH_WAVE_SINE = 0,
    STAGE_SYNTH_WAVE_SAW = 1,
    STAGE_SYNTH_WAVE_SQUARE = 2,
    STAGE_SYNTH_WAVE_TRIANGLE = 3,
    STAGE_SYNTH_WAVE_PULSE = 4
} StageSynthWaveform;

/* FX modulation type values (STAGE_PARAM_FX_MOD_TYPE). */
typedef enum StageFxModType {
    STAGE_FX_MOD_CHORUS = 0,
    STAGE_FX_MOD_TREMOLO = 1,
    STAGE_FX_MOD_PHASER = 2
} StageFxModType;

/* Status codes returned by int-returning entry points. */
typedef enum StageStatus {
    STAGE_OK = 0,
    STAGE_ERROR_INVALID_ARGUMENT = -1,
    STAGE_ERROR_NOT_IMPLEMENTED = -2,
    STAGE_ERROR_QUEUE_FULL = -3,
    STAGE_ERROR_IO = -4
} StageStatus;

/* Opaque engine handle. */
typedef struct StageEngine StageEngine;

/*
 * Create an engine.
 *
 * sample_rate       must be finite and > 0 (implementation limit 1 MHz).
 * max_block_size    must be > 0 (implementation limit 65536). All internal
 *                   buffers are allocated here; stage_process() never
 *                   allocates.
 *
 * Returns NULL on invalid arguments or allocation failure.
 */
STAGE_API StageEngine* stage_create(double sample_rate, uint32_t max_block_size);

/* Destroy an engine. NULL is accepted. Must not race with stage_process(). */
STAGE_API void stage_destroy(StageEngine* engine);

/*
 * Request a reset of voices, envelopes, smoothers and FX state.
 *
 * The request is latched and applied by the next stage_process() call, so
 * this function is safe to call from a control thread while audio is running.
 */
STAGE_API void stage_reset(StageEngine* engine);

/*
 * Push one MIDI message.
 *
 * frame_offset is relative to the next call to stage_process(); it is clamped
 * to the last frame of that block. data must contain a complete channel
 * message: 1 to 3 bytes including the status byte (running status is not
 * supported). Note-on velocity 0 is treated as note-off.
 *
 * Lock-free and bounded. Returns false if the engine is NULL, the arguments
 * are invalid, or the event queue is full. One producer thread per engine.
 */
STAGE_API bool stage_push_midi(StageEngine* engine, uint32_t frame_offset,
                               const uint8_t* data, uint32_t size);

/*
 * Set a parameter.
 *
 * Values are clamped to the documented range by the audio thread. NaN and
 * infinity are rejected. Returns false if the engine is NULL, the id is
 * unknown, the value is not finite, or the parameter queue is full.
 * One producer thread per engine.
 */
STAGE_API bool stage_set_param(StageEngine* engine, uint32_t param_id,
                               float value);

/*
 * Render num_frames stereo frames.
 *
 * out_left and out_right must be distinct, writable buffers with at least
 * num_frames elements. If num_frames exceeds the max_block_size passed to
 * stage_create(), only max_block_size frames are rendered and the remainder
 * is zeroed.
 *
 * Real-time contract: no heap allocation, no mutex, no file or device I/O,
 * no logging. Call from a single audio thread only.
 */
STAGE_API void stage_process(StageEngine* engine, float* out_left,
                             float* out_right, uint32_t num_frames);

/*
 * Load an SFZ instrument into STAGE_SLOT_PIANO.
 *
 * This entry point MUST be called from a worker/control thread, never from
 * the audio thread. It performs file I/O and allocates a fresh sfizz
 * instance on the calling thread, configures it for the engine's sample
 * rate and block size, and then publishes it atomically. The audio thread
 * picks up the new instance at the next block boundary.
 *
 * The previously published instance is moved to a retirement queue. It is
 * destroyed later by a worker thread, never inside stage_process().
 *
 * Only one loader thread may call this function at a time for a given
 * engine. Returns STAGE_OK on success, STAGE_ERROR_INVALID_ARGUMENT for
 * NULL/empty paths, or STAGE_ERROR_IO if the SFZ file could not be loaded.
 */
STAGE_API int stage_load_sfz(StageEngine* engine, const char* sfz_path);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* OPENSTAGE_STAGE_DSP_H */
