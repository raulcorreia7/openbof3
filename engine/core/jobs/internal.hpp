#pragma once

#include <engine/core/jobs/jobs.hpp>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace core {} // namespace core

namespace core::detail {

[[nodiscard]] u32& TlsThreadIndex() noexcept;
[[nodiscard]] const void*& TlsThreadOwner() noexcept;

struct WorkChunk {
    TaskSet* task = nullptr;
    u32 start = 0;
    u32 end = 0;
    AsyncTaskFn detached_fn{};
};

#if defined(__APPLE__) && defined(__aarch64__)
inline constexpr usize kJobCacheLineBytes = 128u;
#else
inline constexpr usize kJobCacheLineBytes = 64u;
#endif

struct alignas(kJobCacheLineBytes) WorkerQueue {
    std::mutex mutex;
    std::deque<WorkChunk> chunks;
};

struct PinnedQueue {
    std::mutex mutex;
    std::deque<PinnedTask*> tasks;
};

} // namespace core::detail

namespace core {

struct JobSystem::Impl {
    static constexpr u32 kForeignThreadSlot = std::numeric_limits<u32>::max();

    u32 num_workers = 1;
    std::vector<std::unique_ptr<detail::WorkerQueue>> queues;
    std::vector<std::unique_ptr<detail::PinnedQueue>> pinned_queues;
    std::vector<std::thread> workers;

    std::mutex state_mtx;
    std::condition_variable state_cv;
    std::atomic<u64> pending_chunks{0};
    std::unique_ptr<std::atomic<u64>[]> pending_pinned;
    std::atomic<bool> stopping{false};
    std::atomic<u32> next_push_queue{0};

    explicit Impl(u32 requested_workers);
    ~Impl();

    [[nodiscard]] u32 LocalThreadSlot() const noexcept;
    [[nodiscard]] bool HasPendingPinned(u32 thread_slot) const noexcept;
    bool PopLocalChunk(u32 queue_idx, detail::WorkChunk& out);
    bool StealChunk(u32 start_queue, detail::WorkChunk& out);
    bool PopPinned(u32 thread_idx, PinnedTask*& out);
    bool TryExecuteOne(u32 thread_idx);
    void WorkerLoop(u32 worker_idx);
};

} // namespace core
