#pragma once

// Lock-free single-producer single-consumer ring buffer with STL container queries.

#include <engine/base/types.hpp>

#include <array>
#include <atomic>
#include <type_traits>
#include <utility>

namespace core {

// One producer and one consumer. An empty slot distinguishes full from empty.
template <class T, usize Capacity> class SPSCRingBuffer {
    static_assert(std::atomic<usize>::is_always_lock_free);
    static_assert(std::is_nothrow_copy_assignable_v<T>);
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1u)) == 0,
                  "SPSCRingBuffer Capacity must be a power of two >= 2");

public:
    using value_type = T;
    using size_type = usize;
    using difference_type = isize;

    SPSCRingBuffer() = default;
    SPSCRingBuffer(const SPSCRingBuffer&) = delete;
    SPSCRingBuffer& operator=(const SPSCRingBuffer&) = delete;
    SPSCRingBuffer(SPSCRingBuffer&&) = delete;
    SPSCRingBuffer& operator=(SPSCRingBuffer&&) = delete;

    [[nodiscard]] static constexpr size_type capacity() noexcept { return Capacity - 1u; }
    [[nodiscard]] static constexpr size_type max_size() noexcept { return Capacity - 1u; }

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

    template <class... Args> bool emplace(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        return push(T(std::forward<Args>(args)...));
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
    [[nodiscard]] size_type size() const noexcept {
        const usize w = write_.load(std::memory_order_acquire);
        const usize r = read_.load(std::memory_order_acquire);
        return (w - r) & kMask;
    }

    [[nodiscard]] bool empty() const noexcept { return size() == 0u; }
    [[nodiscard]] bool full() const noexcept { return size() == capacity(); }
    [[nodiscard]] size_type free_space() const noexcept { return (Capacity - 1u) - size(); }

    // Consumer/single-thread reset.
    void clear() noexcept {
        read_.store(0u, std::memory_order_release);
        write_.store(0u, std::memory_order_release);
    }

private:
    static constexpr usize kMask = Capacity - 1u;

    alignas(64) std::atomic<usize> write_{0};
    alignas(64) std::atomic<usize> read_{0};
    std::array<T, Capacity> buf_{};
};

} // namespace core
