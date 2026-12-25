#pragma once

// Lock-free single-producer single-consumer ring buffer with STL container queries.

#include <engine/core/types.hpp>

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
    [[nodiscard]] static constexpr size_type MaxSize() noexcept { return Capacity - 1u; }

    // Fails without mutating the ring when full. Only the producer thread may call this until push returns.
    bool Push(const T& item) noexcept {
        const usize w = m_write.load(std::memory_order_relaxed);
        const usize next = (w + 1u) & kMask;
        if (next == m_read.load(std::memory_order_acquire)) {
            return false;
        }
        m_buf[w] = item;
        m_write.store(next, std::memory_order_release);
        return true;
    }

    template <class... Args> bool emplace(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        return Push(T(std::forward<Args>(args)...));
    }

    // Fails without mutating `out` when empty. Only the consumer thread may call this until pop returns.
    bool Pop(T& out) noexcept {
        const usize r = m_read.load(std::memory_order_relaxed);
        if (r == m_write.load(std::memory_order_acquire)) {
            return false;
        }
        out = m_buf[r];
        m_read.store((r + 1u) & kMask, std::memory_order_release);
        return true;
    }

    // Exact within a single thread; across threads this is an advisory snapshot of the shared queue depth.
    [[nodiscard]] size_type size() const noexcept {
        const usize w = m_write.load(std::memory_order_acquire);
        const usize r = m_read.load(std::memory_order_acquire);
        return (w - r) & kMask;
    }

    [[nodiscard]] bool empty() const noexcept { return size() == 0u; }
    [[nodiscard]] bool Full() const noexcept { return size() == capacity(); }
    [[nodiscard]] size_type FreeSpace() const noexcept { return (Capacity - 1u) - size(); }

    // Consumer/single-thread reset.
    void clear() noexcept {
        m_read.store(0u, std::memory_order_release);
        m_write.store(0u, std::memory_order_release);
    }

private:
    static constexpr usize kMask = Capacity - 1u;
#if defined(__APPLE__) && defined(__aarch64__)
    static constexpr usize kCacheLineBytes = 128u;
#else
    static constexpr usize kCacheLineBytes = 64u;
#endif

    alignas(kCacheLineBytes) std::atomic<usize> m_write{0};
    alignas(kCacheLineBytes) std::atomic<usize> m_read{0};
    std::array<T, Capacity> m_buf{};
};

} // namespace core
