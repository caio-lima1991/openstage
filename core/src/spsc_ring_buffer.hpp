// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>

namespace openstage {

/**
 * Single-producer / single-consumer lock-free ring buffer.
 *
 * - Capacity is a compile-time power of two.
 * - The usable capacity is Capacity - 1 (one slot distinguishes full/empty).
 * - No allocation happens after construction.
 * - T must be trivially copyable so slot assignment cannot throw.
 *
 * Producer side: try_push() only. Consumer side: try_pop()/empty() only.
 * Multiple producers or multiple consumers are not supported.
 */
template <typename T, std::size_t Capacity>
class SpscRingBuffer {
public:
    static_assert(Capacity >= 2, "Capacity must be at least 2");
    static_assert((Capacity & (Capacity - 1)) == 0,
                  "Capacity must be a power of two");
    static_assert(std::is_trivially_copyable_v<T>,
                  "SpscRingBuffer requires a trivially copyable T");

    SpscRingBuffer() noexcept = default;
    SpscRingBuffer(const SpscRingBuffer&) = delete;
    SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;

    /** Number of elements that can be queued at once. */
    static constexpr std::size_t capacity() noexcept { return Capacity - 1; }

    /** Producer only. Returns false when the queue is full. */
    bool try_push(const T& value) noexcept {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        const std::size_t next = (head + 1) & kMask;
        if (next == tail_.load(std::memory_order_acquire)) {
            return false;
        }
        buffer_[head] = value;
        head_.store(next, std::memory_order_release);
        return true;
    }

    /** Consumer only. Returns false when the queue is empty. */
    bool try_pop(T& value) noexcept {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail == head_.load(std::memory_order_acquire)) {
            return false;
        }
        value = buffer_[tail];
        tail_.store((tail + 1) & kMask, std::memory_order_release);
        return true;
    }

    /** Consumer only. Cheap snapshot; may be stale under concurrency. */
    bool empty() const noexcept {
        return tail_.load(std::memory_order_acquire) ==
               head_.load(std::memory_order_acquire);
    }

    /** Approximate element count; intended for diagnostics, not control flow. */
    std::size_t size_approx() const noexcept {
        const std::size_t head = head_.load(std::memory_order_acquire);
        const std::size_t tail = tail_.load(std::memory_order_acquire);
        return (head + Capacity - tail) & kMask;
    }

private:
    static constexpr std::size_t kMask = Capacity - 1;

    alignas(64) std::atomic<std::size_t> head_{0};
    alignas(64) std::atomic<std::size_t> tail_{0};
    std::array<T, Capacity> buffer_{};
};

} // namespace openstage
