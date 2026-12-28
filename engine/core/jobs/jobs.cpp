#include "internal.hpp"

#include <algorithm>

namespace core {} // namespace core

namespace core::detail {

u32& TlsThreadIndex() noexcept {
    thread_local u32 index = 0;
    return index;
}

const void*& TlsThreadOwner() noexcept {
    thread_local const void* owner = nullptr;
    return owner;
}

} // namespace core::detail

namespace core {

JobSystem::Impl::Impl(u32 requested_workers) {
    constexpr u32 kMaxAutoWorkers = 16u;
    if (requested_workers == 0) {
        if constexpr (platform::os::kDefaultWorkerThreadsHint == 0u) {
            num_workers = 0u;
        } else {
            const u32 hw = std::thread::hardware_concurrency();
            num_workers = std::clamp(hw > 1u ? hw - 1u : 1u, 1u, kMaxAutoWorkers);
        }
    } else {
        num_workers = requested_workers;
    }

    queues.reserve(num_workers);
    for (u32 i = 0; i < num_workers; ++i) {
        queues.push_back(std::make_unique<detail::WorkerQueue>());
    }

    pinned_queues.reserve(num_workers + 1);
    pending_pinned = std::make_unique<std::atomic<u64>[]>(num_workers + 1);
    for (u32 i = 0; i <= num_workers; ++i) {
        pinned_queues.push_back(std::make_unique<detail::PinnedQueue>());
        pending_pinned[i].store(0, std::memory_order_relaxed);
    }

    workers.reserve(num_workers);
    for (u32 i = 0; i < num_workers; ++i) {
        workers.emplace_back([this, worker_idx = i + 1] { WorkerLoop(worker_idx); });
    }
}

JobSystem::Impl::~Impl() {
    {
        std::scoped_lock lock(state_mtx);
        stopping.store(true, std::memory_order_release);
    }
    state_cv.notify_all();
    for (std::thread& t : workers) {
        if (t.joinable()) t.join();
    }
}

u32 JobSystem::Impl::LocalThreadSlot() const noexcept {
    const void* const owner = detail::TlsThreadOwner();
    if (owner == this) {
        const u32 idx = detail::TlsThreadIndex();
        return idx < pinned_queues.size() ? idx : kForeignThreadSlot;
    }
    if (owner == nullptr && detail::TlsThreadIndex() == 0u) {
        return 0u;
    }
    return kForeignThreadSlot;
}

bool JobSystem::Impl::HasPendingPinned(u32 thread_slot) const noexcept {
    return thread_slot < pinned_queues.size() && pending_pinned[thread_slot].load(std::memory_order_acquire) > 0u;
}

bool JobSystem::Impl::PopLocalChunk(u32 queue_idx, detail::WorkChunk& out) {
    detail::WorkerQueue& q = *queues[queue_idx];
    std::scoped_lock lock(q.mutex);
    if (q.chunks.empty()) return false;
    out = std::move(q.chunks.back());
    q.chunks.pop_back();
    pending_chunks.fetch_sub(1, std::memory_order_acq_rel);
    return true;
}

bool JobSystem::Impl::StealChunk(u32 start_queue, detail::WorkChunk& out) {
    for (u32 offset = 0; offset < num_workers; ++offset) {
        const u32 idx = (start_queue + offset) % num_workers;
        detail::WorkerQueue& q = *queues[idx];
        std::scoped_lock lock(q.mutex);
        if (!q.chunks.empty()) {
            out = std::move(q.chunks.front());
            q.chunks.pop_front();
            pending_chunks.fetch_sub(1, std::memory_order_acq_rel);
            return true;
        }
    }
    return false;
}

bool JobSystem::Impl::PopPinned(u32 thread_idx, PinnedTask*& out) {
    if (thread_idx >= pinned_queues.size()) return false;
    detail::PinnedQueue& pq = *pinned_queues[thread_idx];
    std::scoped_lock lock(pq.mutex);
    if (pq.tasks.empty()) return false;
    out = pq.tasks.front();
    pq.tasks.pop_front();
    pending_pinned[thread_idx].fetch_sub(1, std::memory_order_acq_rel);
    return true;
}

bool JobSystem::Impl::TryExecuteOne(u32 thread_idx) {
    // First drain any pinned task targeted to this thread.
    PinnedTask* pinned = nullptr;
    if (PopPinned(thread_idx, pinned)) {
        pinned->Execute();
        {
            std::scoped_lock lock(state_mtx);
            pinned->m_completed.store(true, std::memory_order_release);
        }
        state_cv.notify_all();
        return true;
    }

    detail::WorkChunk chunk{};
    bool got = false;
    if (thread_idx > 0u && thread_idx <= num_workers) {
        const u32 own_q = thread_idx - 1u;
        got = PopLocalChunk(own_q, chunk);
        if (!got && num_workers > 1u) {
            got = StealChunk((own_q + 1u) % num_workers, chunk);
        }
    } else if (num_workers > 0u) {
        got = StealChunk(0u, chunk);
    }

    if (!got) return false;

    const u32 exec_tid = thread_idx <= num_workers ? thread_idx : 0u;
    if (chunk.task != nullptr) {
        chunk.task->ExecuteRange(chunk.start, chunk.end, exec_tid);
        const u32 prev = chunk.task->m_remaining_chunks.fetch_sub(1, std::memory_order_acq_rel);
        if (prev == 1) {
            {
                std::scoped_lock lock(state_mtx);
            }
            state_cv.notify_all();
        }
    } else if (chunk.detached_fn) {
        chunk.detached_fn(exec_tid);
    }
    return true;
}

void JobSystem::Impl::WorkerLoop(u32 worker_idx) {
    const void* const prev_owner = detail::TlsThreadOwner();
    const u32 prev_idx = detail::TlsThreadIndex();
    detail::TlsThreadOwner() = this;
    detail::TlsThreadIndex() = worker_idx;
    for (;;) {
        if (TryExecuteOne(worker_idx)) {
            continue;
        }
        std::unique_lock lock(state_mtx);
        state_cv.wait(lock, [this, worker_idx] {
            return pending_chunks.load(std::memory_order_acquire) > 0 ||
                   pending_pinned[worker_idx].load(std::memory_order_acquire) > 0 ||
                   stopping.load(std::memory_order_acquire);
        });
        if (stopping.load(std::memory_order_acquire) && pending_chunks.load(std::memory_order_acquire) == 0 &&
            pending_pinned[worker_idx].load(std::memory_order_acquire) == 0) {
            break;
        }
    }
    detail::TlsThreadOwner() = prev_owner;
    detail::TlsThreadIndex() = prev_idx;
}

JobSystem::JobSystem(u32 worker_count) : m_impl(std::make_unique<Impl>(worker_count)) {}

JobSystem::~JobSystem() = default;

u32 JobSystem::WorkerCount() const noexcept {
    return m_impl->num_workers;
}

u32 JobSystem::TotalThreads() const noexcept {
    return m_impl->num_workers + 1u;
}

u32 JobSystem::CurrentThreadIndex() noexcept {
    return detail::TlsThreadIndex();
}

} // namespace core
