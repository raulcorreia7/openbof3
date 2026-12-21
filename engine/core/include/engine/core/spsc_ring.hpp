#pragma once

#include <engine/core/types.hpp>

#include <array>
#include <atomic>
#include <type_traits>

namespace engine::core {

using namespace engine::types;

// One producer and one consumer. An empty slot distinguishes full from empty.
template <class T, usize Capacity> class SpscRingBuffer {
    static_assert(std::atomic<usize>::is_always_lock_free);
    static_assert(std::is_nothrow_copy_assignable_v<T>);
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1u)) == 0,
                  "SpscRingBuffer Capacity must be a power of two >= 2");

public:
    SpscRingBuffer() = default;
    SpscRingBuffer(const SpscRingBuffer&) = delete;
    SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;
    SpscRingBuffer(SpscRingBuffer&&) = delete;
    SpscRingBuffer& operator=(SpscRingBuffer&&) = delete;

    [[nodiscard]] static constexpr usize capacity() noexcept { return Capacity - 1u; }

    // Fails without mutating the ring when full. Only the producer thread may call this until push returns.
    bool push(const T& item) noexcept {
        const usize w = write_.load(std::memory_order_relaxed);
        const usize next = (w + 1u) & kMask;
        if (next == read_.load(std::memory_order_acquire)) {
            return false;
        }
        buf_[w] = item;
        write_.store(next, std::memory_order_release);
        return true;
    }

    // Fails without mutating `out` when empty. Only the consumer thread may call this until pop returns.
    bool pop(T& out) noexcept {
        const usize r = read_.load(std::memory_order_relaxed);
        if (r == write_.load(std::memory_order_acquire)) {
            return false;
        }
        out = buf_[r];
        read_.store((r + 1u) & kMask, std::memory_order_release);
        return true;
    }

    // Exact within a single thread; across threads this is an advisory snapshot of the shared queue depth.
    [[nodiscard]] usize size() const noexcept {
        const usize w = write_.load(std::memory_order_acquire);
        const usize r = read_.load(std::memory_order_acquire);
        return (w - r) & kMask;
    }

    [[nodiscard]] usize free_space() const noexcept { return (Capacity - 1u) - size(); }

private:
    static constexpr usize kMask = Capacity - 1u;

    alignas(64) std::atomic<usize> write_{0};
    alignas(64) std::atomic<usize> read_{0};
    std::array<T, Capacity> buf_{};
};

} // namespace engine::core
