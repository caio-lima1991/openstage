// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "midi_input.h"
#include "openstage/stage_dsp.h"

#include <oboe/Oboe.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace openstage_android {

/**
 * Owns the openstage C ABI engine and the low-latency Oboe output stream.
 *
 * Real-time contract of onAudioReady():
 *   - no heap allocation
 *   - no mutex / blocking calls
 *   - no JNI and no I/O
 *   - only lock-free queue operations and stage_process/stage_push_midi
 */
class AndroidAudioEngine final : public oboe::AudioStreamDataCallback,
                                 public oboe::AudioStreamErrorCallback {
  public:
    AndroidAudioEngine(double sample_rate, uint32_t max_frames);
    ~AndroidAudioEngine() override;

    AndroidAudioEngine(const AndroidAudioEngine&) = delete;
    AndroidAudioEngine& operator=(const AndroidAudioEngine&) = delete;

    bool valid() const noexcept { return engine_ != nullptr; }

    int start();
    void stop();
    void reset();
    bool set_param(uint32_t param_id, float value);
    int load_sfz(const char* path);
    int xrun_count() const;
    int sample_rate() const;
    int frames_per_burst() const;
    void panic();

    int attach_midi(JNIEnv* env, int device_id, jobject midi_device,
                    const std::string& name);
    int detach_midi(int device_id);
    int midi_device_count() const;
    int midi_port_count() const;
    std::string midi_summary() const;

    // oboe::AudioStreamDataCallback
    oboe::DataCallbackResult onAudioReady(oboe::AudioStream* stream,
                                          void* audio_data,
                                          int32_t num_frames) override;

    // oboe::AudioStreamErrorCallback
    void onErrorBeforeClose(oboe::AudioStream* stream,
                            oboe::Result error) override;
    void onErrorAfterClose(oboe::AudioStream* stream,
                           oboe::Result error) override;

  private:
    std::shared_ptr<oboe::AudioStream> open_stream(oboe::AudioApi api,
                                                   oboe::SharingMode sharing);
    void reopen_after_error(oboe::AudioStream* failed_stream);
    void clear_ingress();

    StageEngine* engine_{nullptr};
    double sample_rate_{0.0};
    uint32_t max_frames_{0};
    std::unique_ptr<float[]> left_;
    std::unique_ptr<float[]> right_;

    mutable std::mutex lifecycle_mutex_;
    std::shared_ptr<oboe::AudioStream> stream_;
    std::atomic<bool> running_{false};
    std::atomic<int32_t> actual_sample_rate_{0};
    std::atomic<int32_t> frames_per_burst_{0};
    std::atomic<int32_t> xrun_base_{0};
    std::atomic<bool> stream_error_{false};

    static constexpr size_t kMaxEventsPerCallback = 128;
    MidiIngressEvent staging_[kMaxEventsPerCallback]{};
    MidiMpscQueue ingress_;
    MidiInputManager midi_;
};

} // namespace openstage_android
