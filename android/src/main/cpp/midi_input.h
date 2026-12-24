// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <amidi/AMidi.h>
#include <jni.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace openstage_android {

struct MidiIngressEvent {
    uint64_t timestamp_ns{0};
    uint8_t size{0};
    uint8_t data[3]{0, 0, 0};
};

/**
 * Bounded, allocation-free MPMC ingress queue used between AMidi polling
 * threads / JNI control calls and the single audio callback consumer.
 *
 * The audio callback never takes a lock: it only performs lock-free
 * dequeue operations. Producers drop events when the queue is full rather
 * than blocking the MIDI thread.
 */
class MidiMpscQueue {
  public:
    static constexpr std::size_t kCapacity = 512;
    static constexpr std::size_t kMask = kCapacity - 1;

    MidiMpscQueue();
    bool try_push(const MidiIngressEvent& event) noexcept;
    bool try_pop(MidiIngressEvent& event) noexcept;

  private:
    struct Cell {
        std::atomic<std::size_t> sequence{0};
        MidiIngressEvent event{};
    };

    std::atomic<std::size_t> enqueue_pos_{0};
    std::atomic<std::size_t> dequeue_pos_{0};
    Cell cells_[kCapacity];
};

uint64_t monotonic_time_ns() noexcept;

/**
 * Streaming parser for MIDI 1.0 bytes returned by AMidiOutputPort_receive.
 * It handles multi-message packets, running status and SysEx/realtime noise,
 * emitting only complete channel messages that stage_push_midi understands.
 */
class MidiStreamParser {
  public:
    using Emit = void (*)(void* context, const uint8_t* data, uint8_t size);

    void reset() noexcept;
    void feed(const uint8_t* data, std::size_t size, uint64_t timestamp_ns,
              Emit emit, void* context) noexcept;

  private:
    void begin_message(uint8_t status, uint64_t timestamp_ns, Emit emit,
                       void* context) noexcept;
    void feed_byte(uint8_t byte, uint64_t timestamp_ns, Emit emit,
                   void* context) noexcept;

    uint8_t running_status_{0};
    uint8_t buffer_[3]{0, 0, 0};
    uint8_t length_{0};
    uint8_t expected_{0};
    uint64_t timestamp_ns_{0};
    bool in_sysex_{false};
};

/**
 * Manages AMidi device handles and one native polling thread per received
 * port. MIDI bytes are parsed and pushed into the shared lock-free queue;
 * no JNI or allocation happens in the audio callback.
 */
class MidiInputManager {
  public:
    explicit MidiInputManager(MidiMpscQueue* queue);
    ~MidiInputManager();

    MidiInputManager(const MidiInputManager&) = delete;
    MidiInputManager& operator=(const MidiInputManager&) = delete;

    /** Attaches an opened Java android.media.midi.MidiDevice. Returns 0 on success. */
    int attach(JNIEnv* env, int device_id, jobject midi_device,
               const std::string& name);

    /** Detaches a device by its Java MidiDeviceInfo id. Returns 0 on success. */
    int detach(int device_id);

    void detach_all();

    int device_count() const;
    int port_count() const;
    std::string summary() const;

  private:
    struct PortPoller {
        AMidiOutputPort* port{nullptr};
        std::unique_ptr<std::atomic<bool>> running;
        std::thread thread;
    };

    struct DeviceEntry {
        int id{0};
        std::string name;
        std::string type;
        AMidiDevice* device{nullptr};
        std::vector<std::unique_ptr<PortPoller>> pollers;
    };

    static void poll_loop(AMidiOutputPort* port,
                          std::atomic<bool>* running, MidiMpscQueue* queue);

    MidiMpscQueue* queue_;
    mutable std::mutex mutex_;
    std::vector<std::unique_ptr<DeviceEntry>> devices_;
};

} // namespace openstage_android
