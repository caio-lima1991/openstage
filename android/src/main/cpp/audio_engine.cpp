// SPDX-License-Identifier: GPL-3.0-or-later

#include "audio_engine.h"

#include <algorithm>
#include <android/log.h>
#include <cmath>

namespace openstage_android {

namespace {
constexpr const char* kLogTag = "OpenStageAudio";

constexpr int kAudioApiUnknown = 0;
constexpr int kAudioApiAAudio = 1;
constexpr int kAudioApiOpenSLES = 2;
constexpr int kSharingUnknown = 0;
constexpr int kSharingExclusive = 1;
constexpr int kSharingShared = 2;

int32_t map_audio_api(oboe::AudioApi api) noexcept {
    switch (api) {
    case oboe::AudioApi::AAudio:
        return kAudioApiAAudio;
    case oboe::AudioApi::OpenSLES:
        return kAudioApiOpenSLES;
    default:
        return kAudioApiUnknown;
    }
}

int32_t map_sharing_mode(oboe::SharingMode mode) noexcept {
    switch (mode) {
    case oboe::SharingMode::Exclusive:
        return kSharingExclusive;
    case oboe::SharingMode::Shared:
        return kSharingShared;
    default:
        return kSharingUnknown;
    }
}

} // namespace

AndroidAudioEngine::AndroidAudioEngine(double sample_rate, uint32_t max_frames)
    : sample_rate_(sample_rate),
      max_frames_(max_frames),
      midi_(&ingress_) {
    if (!std::isfinite(sample_rate) || sample_rate <= 0.0 ||
        sample_rate > 1.0e6 || max_frames == 0 || max_frames > 65536) {
        return;
    }
    engine_ = stage_create(sample_rate, max_frames);
    if (engine_ == nullptr) {
        return;
    }
    left_ = std::make_unique<float[]>(max_frames);
    right_ = std::make_unique<float[]>(max_frames);
    if (!left_ || !right_) {
        stage_destroy(engine_);
        engine_ = nullptr;
        left_.reset();
        right_.reset();
    }
    frames_per_burst_.store(static_cast<int32_t>(max_frames),
                            std::memory_order_relaxed);
    actual_sample_rate_.store(static_cast<int32_t>(sample_rate),
                              std::memory_order_relaxed);
}

AndroidAudioEngine::~AndroidAudioEngine() {
    stop();
    midi_.detach_all();
    if (engine_ != nullptr) {
        stage_destroy(engine_);
        engine_ = nullptr;
    }
}

std::shared_ptr<oboe::AudioStream> AndroidAudioEngine::open_stream(
    oboe::AudioApi api, oboe::SharingMode sharing) {
    const uint32_t requested =
        requested_buffer_frames_.load(std::memory_order_relaxed);

    oboe::AudioStreamBuilder builder;
    builder.setDirection(oboe::Direction::Output)
        ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
        ->setSharingMode(sharing)
        ->setFormat(oboe::AudioFormat::Float)
        ->setChannelCount(oboe::ChannelCount::Stereo)
        ->setSampleRate(static_cast<int32_t>(sample_rate_))
        ->setUsage(oboe::Usage::Media)
        ->setContentType(oboe::ContentType::Music)
        ->setAudioApi(api)
        ->setDataCallback(this)
        ->setErrorCallback(this);
    if (requested > 0) {
        builder.setFramesPerDataCallback(static_cast<int32_t>(requested));
    }

    std::shared_ptr<oboe::AudioStream> stream;
    const oboe::Result result = builder.openStream(stream);
    if (result != oboe::Result::OK || !stream) {
        return nullptr;
    }

    const int32_t burst = stream->getFramesPerBurst();
    if (burst > 0) {
        // Two bursts is the usual low-latency sweet spot; an explicit
        // callback size may require a slightly larger capacity. Request it
        // best-effort and ignore devices that refuse to resize.
        const int32_t target = std::max<int32_t>(
            burst * 2, requested > 0 ? static_cast<int32_t>(requested) : 0);
        (void)stream->setBufferSizeInFrames(target);
    }
    return stream;
}

void AndroidAudioEngine::update_stream_telemetry(
    const std::shared_ptr<oboe::AudioStream>& stream) {
    if (!stream) {
        audio_api_.store(kAudioApiUnknown, std::memory_order_release);
        sharing_mode_.store(kSharingUnknown, std::memory_order_release);
        return;
    }
    frames_per_burst_.store(stream->getFramesPerBurst(),
                            std::memory_order_release);
    actual_sample_rate_.store(stream->getSampleRate(),
                              std::memory_order_release);
    audio_api_.store(map_audio_api(stream->getAudioApi()),
                     std::memory_order_release);
    sharing_mode_.store(map_sharing_mode(stream->getSharingMode()),
                        std::memory_order_release);
}

int AndroidAudioEngine::open_and_start_stream_locked() {
    std::shared_ptr<oboe::AudioStream> stream =
        open_stream(oboe::AudioApi::AAudio, oboe::SharingMode::Exclusive);
    if (!stream) {
        stream =
            open_stream(oboe::AudioApi::AAudio, oboe::SharingMode::Shared);
    }
    if (!stream) {
        // Let Oboe pick AAudio or OpenSL ES automatically.
        stream = open_stream(oboe::AudioApi::Unspecified,
                             oboe::SharingMode::Shared);
    }
    if (!stream) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                            "Unable to open a low-latency output stream");
        return -1;
    }

    stream_error_.store(false, std::memory_order_release);
    stream_xruns_accounted_ = 0;
    update_stream_telemetry(stream);
    stream_ = std::move(stream);
    running_.store(true, std::memory_order_release);

    const oboe::Result start_result = stream_->requestStart();
    if (start_result != oboe::Result::OK) {
        running_.store(false, std::memory_order_release);
        stream_->close();
        stream_.reset();
        stream_xruns_accounted_ = 0;
        update_stream_telemetry(nullptr);
        __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                            "requestStart failed: %s",
                            oboe::convertToText(start_result));
        return -2;
    }
    return STAGE_OK;
}

int AndroidAudioEngine::start() {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (engine_ == nullptr) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }
    if (running_.load(std::memory_order_acquire) && stream_) {
        return STAGE_OK;
    }
    clear_ingress();
    reset_dsp_state();
    return open_and_start_stream_locked();
}

void AndroidAudioEngine::account_stream_xruns_locked() const {
    if (!stream_) {
        return;
    }
    const auto xruns = stream_->getXRunCount();
    if (!xruns) {
        return;
    }
    const int32_t current = std::max(0, xruns.value());
    if (current > stream_xruns_accounted_) {
        xrun_count_.fetch_add(current - stream_xruns_accounted_,
                              std::memory_order_relaxed);
        stream_xruns_accounted_ = current;
    }
}

void AndroidAudioEngine::stop_stream_locked() {
    account_stream_xruns_locked();
    if (stream_) {
        (void)stream_->stop();
        stream_->close();
        stream_.reset();
    }
    stream_xruns_accounted_ = 0;
    update_stream_telemetry(nullptr);
}

void AndroidAudioEngine::stop() {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    running_.store(false, std::memory_order_release);
    stop_stream_locked();
}

void AndroidAudioEngine::clear_ingress() {
    MidiIngressEvent event;
    while (ingress_.try_pop(event)) {
    }
}

void AndroidAudioEngine::reset_dsp_state() {
    if (engine_ != nullptr) {
        stage_reset(engine_);
    }
}

void AndroidAudioEngine::reset() {
    reset_dsp_state();
}

bool AndroidAudioEngine::set_param(uint32_t param_id, float value) {
    if (engine_ == nullptr) {
        return false;
    }
    return stage_set_param(engine_, param_id, value);
}

int AndroidAudioEngine::load_sfz(const char* path) {
    if (engine_ == nullptr) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }
    return stage_load_sfz(engine_, path);
}

int AndroidAudioEngine::xrun_count() const {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    account_stream_xruns_locked();
    return xrun_count_.load(std::memory_order_relaxed);
}

int AndroidAudioEngine::sample_rate() const {
    return actual_sample_rate_.load(std::memory_order_relaxed);
}

int AndroidAudioEngine::frames_per_burst() const {
    return frames_per_burst_.load(std::memory_order_relaxed);
}

int AndroidAudioEngine::set_buffer_frames(uint32_t frames) {
    if (frames > max_frames_) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (engine_ == nullptr) {
        return STAGE_ERROR_INVALID_ARGUMENT;
    }
    if (requested_buffer_frames_.load(std::memory_order_relaxed) == frames) {
        return STAGE_OK;
    }
    requested_buffer_frames_.store(frames, std::memory_order_release);
    if (!stream_) {
        return STAGE_OK;
    }

    // Rebuild the stream on this control thread so the new callback size is
    // applied at open time. The audio callback is stopped before the engine
    // state is reset, preventing stuck notes on the old configuration.
    const bool was_running = running_.load(std::memory_order_acquire);
    running_.store(false, std::memory_order_release);
    stop_stream_locked();
    clear_ingress();
    reset_dsp_state();
    return was_running ? open_and_start_stream_locked() : STAGE_OK;
}

int AndroidAudioEngine::buffer_frames() const {
    return static_cast<int>(
        requested_buffer_frames_.load(std::memory_order_relaxed));
}

uint64_t AndroidAudioEngine::callback_count() const {
    return callback_count_.load(std::memory_order_relaxed);
}

uint64_t AndroidAudioEngine::last_callback_us() const {
    return last_callback_us_.load(std::memory_order_relaxed);
}

uint64_t AndroidAudioEngine::max_callback_us() const {
    return max_callback_us_.load(std::memory_order_relaxed);
}

int AndroidAudioEngine::audio_api() const {
    return audio_api_.load(std::memory_order_relaxed);
}

int AndroidAudioEngine::sharing_mode() const {
    return sharing_mode_.load(std::memory_order_relaxed);
}

uint64_t AndroidAudioEngine::last_midi_cc() const {
    return last_midi_cc_.load(std::memory_order_acquire);
}

void AndroidAudioEngine::panic() {
    const uint64_t now = monotonic_time_ns();
    for (int channel = 0; channel < 16; ++channel) {
        const uint8_t status = static_cast<uint8_t>(0xB0u | channel);
        MidiIngressEvent all_notes_off{};
        all_notes_off.timestamp_ns = now;
        all_notes_off.size = 3;
        all_notes_off.data[0] = status;
        all_notes_off.data[1] = 123; // All Notes Off
        all_notes_off.data[2] = 0;
        (void)ingress_.try_push(all_notes_off);

        MidiIngressEvent all_sound_off{};
        all_sound_off.timestamp_ns = now;
        all_sound_off.size = 3;
        all_sound_off.data[0] = status;
        all_sound_off.data[1] = 120; // All Sound Off
        all_sound_off.data[2] = 0;
        (void)ingress_.try_push(all_sound_off);
    }
}

int AndroidAudioEngine::attach_midi(JNIEnv* env, int device_id,
                                    jobject midi_device,
                                    const std::string& name) {
    return midi_.attach(env, device_id, midi_device, name);
}

int AndroidAudioEngine::detach_midi(int device_id) {
    return midi_.detach(device_id);
}

int AndroidAudioEngine::midi_device_count() const {
    return midi_.device_count();
}

int AndroidAudioEngine::midi_port_count() const { return midi_.port_count(); }

std::string AndroidAudioEngine::midi_summary() const {
    return midi_.summary();
}

oboe::DataCallbackResult AndroidAudioEngine::onAudioReady(
    oboe::AudioStream* /*stream*/, void* audio_data, int32_t num_frames) {
    auto* output = static_cast<float*>(audio_data);
    if (output == nullptr || engine_ == nullptr || num_frames <= 0 ||
        !left_ || !right_) {
        return oboe::DataCallbackResult::Continue;
    }

    const uint64_t block_start_ns = monotonic_time_ns();

    size_t event_count = 0;
    MidiIngressEvent event;
    while (event_count < kMaxEventsPerCallback && ingress_.try_pop(event)) {
        staging_[event_count++] = event;
    }

    const int32_t chunk_limit = static_cast<int32_t>(max_frames_);
    for (int32_t base = 0; base < num_frames; base += chunk_limit) {
        const int32_t chunk = std::min(chunk_limit, num_frames - base);
        for (size_t i = 0; i < event_count; ++i) {
            MidiIngressEvent& entry = staging_[i];
            if (entry.size == 0) {
                continue;
            }
            int64_t offset_frames = 0;
            if (entry.timestamp_ns >= block_start_ns) {
                const double delta_s =
                    static_cast<double>(entry.timestamp_ns - block_start_ns) /
                    1.0e9;
                offset_frames =
                    static_cast<int64_t>(delta_s * sample_rate_);
            }
            const int32_t offset = static_cast<int32_t>(std::clamp<int64_t>(
                offset_frames, 0, static_cast<int64_t>(num_frames - 1)));
            if (offset >= base && offset < base + chunk) {
                const uint8_t status = entry.data[0];
                if (entry.size >= 3 && (status & 0xF0u) == 0xB0u) {
                    // Publish the last channel CC for MIDI Learn. Only the
                    // audio thread writes this atomic; readers never block.
                    const uint64_t previous =
                        last_midi_cc_.load(std::memory_order_relaxed);
                    const uint64_t sequence =
                        static_cast<uint32_t>(previous >> 32) + 1u;
                    const uint64_t packed =
                        (sequence << 32) |
                        (static_cast<uint64_t>(entry.data[1]) << 8) |
                        static_cast<uint64_t>(entry.data[2]);
                    last_midi_cc_.store(packed, std::memory_order_release);
                }
                (void)stage_push_midi(
                    engine_, static_cast<uint32_t>(offset - base), entry.data,
                    entry.size);
                entry.size = 0;
            }
        }

        stage_process(engine_, left_.get(), right_.get(),
                      static_cast<uint32_t>(chunk));
        for (int32_t frame = 0; frame < chunk; ++frame) {
            const int32_t out_index = (base + frame) * 2;
            output[out_index] = left_[frame];
            output[out_index + 1] = right_[frame];
        }
    }

    // Telemetry is lock-free and allocation-free: a single monotonic
    // timestamp pair plus relaxed/exchange CAS updates kept off the control
    // path. The contract of onAudioReady allows clock_gettime (vDSO).
    const uint64_t elapsed_us =
        (monotonic_time_ns() - block_start_ns) / 1000u;
    callback_count_.fetch_add(1, std::memory_order_relaxed);
    last_callback_us_.store(elapsed_us, std::memory_order_relaxed);
    uint64_t previous_max = max_callback_us_.load(std::memory_order_relaxed);
    while (elapsed_us > previous_max &&
           !max_callback_us_.compare_exchange_weak(
               previous_max, elapsed_us, std::memory_order_relaxed,
               std::memory_order_relaxed)) {
    }

    return oboe::DataCallbackResult::Continue;
}

void AndroidAudioEngine::onErrorBeforeClose(oboe::AudioStream* /*stream*/,
                                            oboe::Result error) {
    stream_error_.store(error != oboe::Result::OK,
                        std::memory_order_release);
}

void AndroidAudioEngine::onErrorAfterClose(oboe::AudioStream* stream,
                                           oboe::Result error) {
    stream_error_.store(error != oboe::Result::OK,
                        std::memory_order_release);
    if (error == oboe::Result::OK || engine_ == nullptr ||
        !running_.load(std::memory_order_acquire)) {
        return;
    }
    reopen_after_error(stream);
}

void AndroidAudioEngine::reopen_after_error(oboe::AudioStream* failed_stream) {
    // Called from Oboe's error thread after the stream was closed. try_lock
    // avoids deadlocking if stop() is concurrently closing the stream on the
    // control thread.
    std::unique_lock<std::mutex> lock(lifecycle_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || !running_.load(std::memory_order_acquire)) {
        return;
    }
    if (stream_ && stream_.get() != failed_stream) {
        return; // A newer stream is already active.
    }
    account_stream_xruns_locked();
    stream_.reset();
    stream_xruns_accounted_ = 0;
    // The failed stream may have dropped note-off messages. Drop queued
    // stale events and latch a full DSP reset before rendering resumes.
    clear_ingress();
    reset_dsp_state();

    const int result = open_and_start_stream_locked();
    if (result != STAGE_OK) {
        running_.store(false, std::memory_order_release);
        __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                            "Unable to reopen output stream after error");
    }
}

} // namespace openstage_android
