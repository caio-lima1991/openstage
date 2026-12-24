// SPDX-License-Identifier: GPL-3.0-or-later

#include "audio_engine.h"

#include <jni.h>

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace {

std::mutex g_registry_mutex;
std::unordered_map<jlong, std::shared_ptr<openstage_android::AndroidAudioEngine>>
    g_engines;
jlong g_next_handle = 1;

std::shared_ptr<openstage_android::AndroidAudioEngine> lookup_engine(
    jlong handle) {
    if (handle == 0) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    const auto it = g_engines.find(handle);
    return it == g_engines.end() ? nullptr : it->second;
}

std::shared_ptr<openstage_android::AndroidAudioEngine> take_engine(
    jlong handle) {
    if (handle == 0) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    const auto it = g_engines.find(handle);
    if (it == g_engines.end()) {
        return nullptr;
    }
    auto engine = std::move(it->second);
    g_engines.erase(it);
    return engine;
}

std::string to_string(JNIEnv* env, jstring value) {
    if (value == nullptr) {
        return {};
    }
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (chars == nullptr) {
        return {};
    }
    std::string result(chars);
    env->ReleaseStringUTFChars(value, chars);
    return result;
}

} // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeCreate(
    JNIEnv* /*env*/, jobject /*thiz*/, jint sample_rate, jint max_frames) {
    if (sample_rate < 8000 || sample_rate > 192000 || max_frames <= 0 ||
        max_frames > 65536) {
        return 0;
    }
    auto engine = std::make_shared<openstage_android::AndroidAudioEngine>(
        static_cast<double>(sample_rate), static_cast<uint32_t>(max_frames));
    if (!engine->valid()) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_registry_mutex);
    const jlong handle = g_next_handle++;
    g_engines.emplace(handle, std::move(engine));
    return handle;
}

extern "C" JNIEXPORT void JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeDestroy(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = take_engine(handle);
    if (engine) {
        engine->stop();
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeStart(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine ? engine->start() : STAGE_ERROR_INVALID_ARGUMENT;
}

extern "C" JNIEXPORT void JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeStop(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    if (engine) {
        engine->stop();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeReset(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    if (engine) {
        engine->reset();
    }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeSetParam(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle, jint param_id,
    jfloat value) {
    auto engine = lookup_engine(handle);
    if (!engine) {
        return JNI_FALSE;
    }
    return engine->set_param(static_cast<uint32_t>(param_id), value)
               ? JNI_TRUE
               : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeLoadSfz(
    JNIEnv* env, jobject /*thiz*/, jlong handle, jstring sfz_path) {
    auto engine = lookup_engine(handle);
    if (!engine) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }
    const std::string path = to_string(env, sfz_path);
    if (path.empty()) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }
    return engine->load_sfz(path.c_str());
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetXRunCount(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine ? engine->xrun_count() : 0;
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetSampleRate(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine ? engine->sample_rate() : 0;
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetFramesPerBurst(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine ? engine->frames_per_burst() : 0;
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeSetBufferFrames(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle, jint frames) {
    auto engine = lookup_engine(handle);
    if (!engine || frames < 0) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }
    return engine->set_buffer_frames(static_cast<uint32_t>(frames));
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetBufferFrames(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine ? engine->buffer_frames() : 0;
}

extern "C" JNIEXPORT jlong JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetCallbackCount(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine
               ? static_cast<jlong>(engine->callback_count())
               : 0;
}

extern "C" JNIEXPORT jlong JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetLastCallbackUs(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine
               ? static_cast<jlong>(engine->last_callback_us())
               : 0;
}

extern "C" JNIEXPORT jlong JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetMaxCallbackUs(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine
               ? static_cast<jlong>(engine->max_callback_us())
               : 0;
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetAudioApi(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine ? engine->audio_api() : 0;
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetSharingMode(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine ? engine->sharing_mode() : 0;
}

extern "C" JNIEXPORT jlong JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetLastMidiCc(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine
               ? static_cast<jlong>(engine->last_midi_cc())
               : 0;
}

extern "C" JNIEXPORT void JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativePanic(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    if (engine) {
        engine->panic();
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeAttachMidiDevice(
    JNIEnv* env, jobject /*thiz*/, jlong handle, jint device_id,
    jobject midi_device, jstring name) {
    auto engine = lookup_engine(handle);
    if (!engine) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }
    return engine->attach_midi(env, static_cast<int>(device_id), midi_device,
                               to_string(env, name));
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeDetachMidiDevice(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle, jint device_id) {
    auto engine = lookup_engine(handle);
    if (!engine) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }
    return engine->detach_midi(static_cast<int>(device_id));
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetMidiDeviceCount(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine ? engine->midi_device_count() : 0;
}

extern "C" JNIEXPORT jint JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetMidiPortCount(
    JNIEnv* /*env*/, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    return engine ? engine->midi_port_count() : 0;
}

extern "C" JNIEXPORT jstring JNICALL
Java_audio_openstage_android_nativebridge_NativeStage_nativeGetMidiSummary(
    JNIEnv* env, jobject /*thiz*/, jlong handle) {
    auto engine = lookup_engine(handle);
    const std::string summary = engine ? engine->midi_summary() : std::string();
    return env->NewStringUTF(summary.c_str());
}

JNIEXPORT jint JNI_OnLoad(JavaVM* /*vm*/, void* /*reserved*/) {
    return JNI_VERSION_1_6;
}
