#pragma once

#include <engine/base/jobs.hpp>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace core {

namespace detail {

[[nodiscard]] u32& tls_thread_index() noexcept;

struct WorkChunk {
    TaskSet* task = nullptr;
    u32 start = 0;
    u32 end = 0;
    AsyncTaskFn detached_fn{};
};

struct WorkerQueue {
    std::mutex mutex;
    std::deque<WorkChunk> chunks;
};

struct PinnedQueue {
    std::mutex mutex;
    std::deque<PinnedTask*> tasks;
};

} // namespace detail

struct JobSystem::Impl {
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

    bool pop_local_chunk(u32 queue_idx, detail::WorkChunk& out);
    bool steal_chunk(u32 start_queue, detail::WorkChunk& out);
    bool pop_pinned(u32 thread_idx, PinnedTask*& out);
    bool try_execute_one(u32 thread_idx);
    void worker_loop(u32 worker_idx);
};

} // namespace core
