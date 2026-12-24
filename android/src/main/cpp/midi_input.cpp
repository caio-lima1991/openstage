// SPDX-License-Identifier: GPL-3.0-or-later

#include "midi_input.h"

#include <chrono>
#include <ctime>
#include <thread>

namespace openstage_android {

MidiMpscQueue::MidiMpscQueue() {
    for (std::size_t i = 0; i < kCapacity; ++i) {
        cells_[i].sequence.store(i, std::memory_order_relaxed);
    }
}

bool MidiMpscQueue::try_push(const MidiIngressEvent& event) noexcept {
    std::size_t pos = enqueue_pos_.load(std::memory_order_relaxed);
    for (;;) {
        Cell& cell = cells_[pos & kMask];
        const std::size_t seq = cell.sequence.load(std::memory_order_acquire);
        const std::intptr_t diff =
            static_cast<std::intptr_t>(seq) - static_cast<std::intptr_t>(pos);
        if (diff == 0) {
            if (enqueue_pos_.compare_exchange_weak(
                    pos, pos + 1, std::memory_order_relaxed)) {
                cell.event = event;
                cell.sequence.store(pos + 1, std::memory_order_release);
                return true;
            }
        } else if (diff < 0) {
            return false;
        } else {
            pos = enqueue_pos_.load(std::memory_order_relaxed);
        }
    }
}

bool MidiMpscQueue::try_pop(MidiIngressEvent& event) noexcept {
    std::size_t pos = dequeue_pos_.load(std::memory_order_relaxed);
    for (;;) {
        Cell& cell = cells_[pos & kMask];
        const std::size_t seq = cell.sequence.load(std::memory_order_acquire);
        const std::intptr_t diff = static_cast<std::intptr_t>(seq) -
                                   static_cast<std::intptr_t>(pos + 1);
        if (diff == 0) {
            if (dequeue_pos_.compare_exchange_weak(
                    pos, pos + 1, std::memory_order_relaxed)) {
                event = cell.event;
                cell.sequence.store(pos + kMask + 1, std::memory_order_release);
                return true;
            }
        } else if (diff < 0) {
            return false;
        } else {
            pos = dequeue_pos_.load(std::memory_order_relaxed);
        }
    }
}

uint64_t monotonic_time_ns() noexcept {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ull +
           static_cast<uint64_t>(ts.tv_nsec);
}

void MidiStreamParser::reset() noexcept {
    running_status_ = 0;
    length_ = 0;
    expected_ = 0;
    in_sysex_ = false;
}

namespace {

constexpr uint8_t message_length(uint8_t status) noexcept {
    const uint8_t type = status & 0xF0u;
    switch (type) {
    case 0xC0u:
    case 0xD0u:
        return 2;
    case 0x80u:
    case 0x90u:
    case 0xA0u:
    case 0xB0u:
    case 0xE0u:
        return 3;
    default:
        return 0;
    }
}

bool is_supported_channel_message(uint8_t status) noexcept {
    const uint8_t type = status & 0xF0u;
    return type == 0x80u || type == 0x90u || type == 0xB0u ||
           type == 0xE0u;
}

} // namespace

void MidiStreamParser::begin_message(uint8_t status, uint64_t timestamp_ns,
                                     Emit emit, void* context) noexcept {
    (void)emit;
    (void)context;
    const uint8_t len = message_length(status);
    if (len == 0) {
        running_status_ = 0;
        length_ = 0;
        expected_ = 0;
        return;
    }
    running_status_ = status;
    buffer_[0] = status;
    length_ = 1;
    expected_ = len;
    timestamp_ns_ = timestamp_ns;
}

void MidiStreamParser::feed_byte(uint8_t byte, uint64_t timestamp_ns,
                                 Emit emit, void* context) noexcept {
    if (byte >= 0xF8u) {
        // System realtime bytes may interleave anywhere; ignore them.
        return;
    }
    if (byte >= 0x80u) {
        in_sysex_ = false;
        if (byte >= 0xF0u) {
            // System common / SysEx: cancel running status, do not forward.
            if (byte == 0xF0u) {
                in_sysex_ = true;
            }
            running_status_ = 0;
            length_ = 0;
            expected_ = 0;
            return;
        }
        begin_message(byte, timestamp_ns, emit, context);
        return;
    }
    if (in_sysex_) {
        return;
    }
    if (running_status_ == 0) {
        return;
    }
    if (length_ == 0) {
        // Running status continuation.
        buffer_[0] = running_status_;
        length_ = 1;
        expected_ = message_length(running_status_);
        timestamp_ns_ = timestamp_ns;
        if (expected_ == 0) {
            running_status_ = 0;
            return;
        }
    }
    buffer_[length_++] = static_cast<uint8_t>(byte & 0x7Fu);
    if (length_ == expected_) {
        if (is_supported_channel_message(buffer_[0])) {
            emit(context, buffer_, expected_);
        }
        length_ = 0;
    }
}

void MidiStreamParser::feed(const uint8_t* data, std::size_t size,
                            uint64_t timestamp_ns, Emit emit,
                            void* context) noexcept {
    if (data == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < size; ++i) {
        feed_byte(data[i], timestamp_ns, emit, context);
    }
}

MidiInputManager::MidiInputManager(MidiMpscQueue* queue) : queue_(queue) {}

MidiInputManager::~MidiInputManager() { detach_all(); }

void MidiInputManager::poll_loop(AMidiOutputPort* port,
                                 std::atomic<bool>* running,
                                 MidiMpscQueue* queue) {
    if (port == nullptr || running == nullptr || queue == nullptr) {
        return;
    }
    uint8_t buffer[256];
    MidiStreamParser parser;
    // emit_parsed needs a manager-like context with queue + timestamp. Use a
    // tiny adapter stored on the stack and pass it as context.
    struct EmitContext {
        MidiMpscQueue* queue;
        uint64_t timestamp_ns;
        static void emit(void* raw, const uint8_t* data, uint8_t size) {
            auto* ctx = static_cast<EmitContext*>(raw);
            if (ctx == nullptr || ctx->queue == nullptr || data == nullptr ||
                size == 0 || size > 3) {
                return;
            }
            MidiIngressEvent event{};
            event.timestamp_ns = ctx->timestamp_ns;
            event.size = size;
            for (uint8_t i = 0; i < size; ++i) {
                event.data[i] = data[i];
            }
            ctx->queue->try_push(event);
        }
    } emit_ctx{queue, 0};

    while (running->load(std::memory_order_acquire)) {
        int32_t opcode = 0;
        std::size_t num_bytes = 0;
        int64_t timestamp = 0;
        const ssize_t received = AMidiOutputPort_receive(
            port, &opcode, buffer, sizeof(buffer), &num_bytes, &timestamp);
        if (received > 0) {
            if (opcode == AMIDI_OPCODE_DATA && num_bytes > 0) {
                const uint64_t ts = timestamp > 0
                                        ? static_cast<uint64_t>(timestamp)
                                        : monotonic_time_ns();
                emit_ctx.timestamp_ns = ts;
                parser.feed(buffer, num_bytes, ts, &EmitContext::emit,
                            &emit_ctx);
            } else if (opcode == AMIDI_OPCODE_FLUSH) {
                parser.reset();
            }
        } else if (received < 0) {
            // Device disappeared or port error: stop this poller.
            break;
        } else {
            // Non-blocking receive; poll at ~1 kHz without burning CPU.
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
    }
}

int MidiInputManager::attach(JNIEnv* env, int device_id, jobject midi_device,
                             const std::string& name) {
    if (env == nullptr || midi_device == nullptr) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& existing : devices_) {
        if (existing->id == device_id) {
            // Idempotent attach: a duplicate JNI call must never spawn a
            // second AMidi polling thread for the same device.
            return 0;
        }
    }

    AMidiDevice* device = nullptr;
    const media_status_t status =
        AMidiDevice_fromJava(env, midi_device, &device);
    if (status != AMEDIA_OK || device == nullptr) {
        return static_cast<int>(status == AMEDIA_OK ? AMEDIA_ERROR_UNKNOWN
                                                    : status);
    }

    auto entry = std::make_unique<DeviceEntry>();
    entry->id = device_id;
    entry->name = name.empty() ? "MIDI Device" : name;
    entry->device = device;

    const int32_t type = AMidiDevice_getType(device);
    switch (type) {
    case AMIDI_DEVICE_TYPE_USB:
        entry->type = "USB";
        break;
    case AMIDI_DEVICE_TYPE_VIRTUAL:
        entry->type = "Virtual";
        break;
    case AMIDI_DEVICE_TYPE_BLUETOOTH:
        entry->type = "BLE";
        break;
    default:
        entry->type = "MIDI";
        break;
    }

    const ssize_t port_count = AMidiDevice_getNumOutputPorts(device);
    if (port_count > 0) {
        for (int32_t port_index = 0; port_index < port_count; ++port_index) {
            AMidiOutputPort* output_port = nullptr;
            const media_status_t port_status = AMidiOutputPort_open(
                device, port_index, &output_port);
            if (port_status != AMEDIA_OK || output_port == nullptr) {
                continue;
            }
            auto poller = std::make_unique<PortPoller>();
            poller->port = output_port;
            poller->running = std::make_unique<std::atomic<bool>>(true);
            poller->thread = std::thread(
                &MidiInputManager::poll_loop, output_port,
                poller->running.get(), queue_);
            entry->pollers.push_back(std::move(poller));
        }
    }

    devices_.push_back(std::move(entry));
    return 0;
}

int MidiInputManager::detach(int device_id) {
    std::unique_ptr<DeviceEntry> removed;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = devices_.begin(); it != devices_.end(); ++it) {
            if ((*it)->id == device_id) {
                removed = std::move(*it);
                devices_.erase(it);
                break;
            }
        }
    }
    if (!removed) {
        return -1;
    }
    for (auto& poller : removed->pollers) {
        if (poller->running) {
            poller->running->store(false, std::memory_order_release);
        }
    }
    for (auto& poller : removed->pollers) {
        if (poller->thread.joinable()) {
            poller->thread.join();
        }
        if (poller->port != nullptr) {
            AMidiOutputPort_close(poller->port);
            poller->port = nullptr;
        }
    }
    if (removed->device != nullptr) {
        AMidiDevice_release(removed->device);
        removed->device = nullptr;
    }
    return 0;
}

void MidiInputManager::detach_all() {
    std::vector<std::unique_ptr<DeviceEntry>> to_close;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        to_close.swap(devices_);
    }
    for (auto& entry : to_close) {
        for (auto& poller : entry->pollers) {
            if (poller->running) {
                poller->running->store(false, std::memory_order_release);
            }
        }
        for (auto& poller : entry->pollers) {
            if (poller->thread.joinable()) {
                poller->thread.join();
            }
            if (poller->port != nullptr) {
                AMidiOutputPort_close(poller->port);
                poller->port = nullptr;
            }
        }
        if (entry->device != nullptr) {
            AMidiDevice_release(entry->device);
            entry->device = nullptr;
        }
    }
}

int MidiInputManager::device_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<int>(devices_.size());
}

int MidiInputManager::port_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    int count = 0;
    for (const auto& entry : devices_) {
        count += static_cast<int>(entry->pollers.size());
    }
    return count;
}

std::string MidiInputManager::summary() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string result;
    for (const auto& entry : devices_) {
        if (!result.empty()) {
            result += ", ";
        }
        if (!entry->type.empty()) {
            result += entry->type + ": ";
        }
        result += entry->name;
    }
    return result;
}

} // namespace openstage_android
