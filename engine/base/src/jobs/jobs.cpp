#include "jobs_internal.hpp"

namespace core {

namespace detail {

u32& tls_thread_index() noexcept {
    thread_local u32 index = 0;
    return index;
}

} // namespace detail

JobSystem::Impl::Impl(u32 requested_workers) {
    if (requested_workers == 0) {
        const u32 hw = std::thread::hardware_concurrency();
        num_workers = hw > 1 ? hw - 1 : 1u;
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
        workers.emplace_back([this, worker_idx = i + 1] { worker_loop(worker_idx); });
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

bool JobSystem::Impl::pop_local_chunk(u32 queue_idx, detail::WorkChunk& out) {
    detail::WorkerQueue& q = *queues[queue_idx];
    std::scoped_lock lock(q.mutex);
    if (q.chunks.empty()) return false;
    out = std::move(q.chunks.back());
    q.chunks.pop_back();
    pending_chunks.fetch_sub(1, std::memory_order_acq_rel);
    return true;
}

bool JobSystem::Impl::steal_chunk(u32 start_queue, detail::WorkChunk& out) {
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

bool JobSystem::Impl::pop_pinned(u32 thread_idx, PinnedTask*& out) {
    if (thread_idx >= pinned_queues.size()) return false;
    detail::PinnedQueue& pq = *pinned_queues[thread_idx];
    std::scoped_lock lock(pq.mutex);
    if (pq.tasks.empty()) return false;
    out = pq.tasks.front();
    pq.tasks.pop_front();
    pending_pinned[thread_idx].fetch_sub(1, std::memory_order_acq_rel);
    return true;
}

bool JobSystem::Impl::try_execute_one(u32 thread_idx) {
    // First drain any pinned task targeted to this thread.
    PinnedTask* pinned = nullptr;
    if (pop_pinned(thread_idx, pinned)) {
        pinned->execute();
        {
            std::scoped_lock lock(state_mtx);
            pinned->completed_.store(true, std::memory_order_release);
        }
        state_cv.notify_all();
        return true;
    }

    detail::WorkChunk chunk{};
    bool got = false;
    if (thread_idx > 0 && thread_idx <= num_workers) {
        const u32 own_q = thread_idx - 1;
        got = pop_local_chunk(own_q, chunk);
        if (!got && num_workers > 1) {
            got = steal_chunk((own_q + 1) % num_workers, chunk);
        }
    } else {
        got = steal_chunk(0, chunk);
    }

    if (!got) return false;

    if (chunk.task != nullptr) {
        chunk.task->execute_range(chunk.start, chunk.end, thread_idx);
        const u32 prev = chunk.task->remaining_chunks_.fetch_sub(1, std::memory_order_acq_rel);
        if (prev == 1) {
            {
                std::scoped_lock lock(state_mtx);
            }
            state_cv.notify_all();
        }
    } else if (chunk.detached_fn) {
        chunk.detached_fn(thread_idx);
    }
    return true;
}

void JobSystem::Impl::worker_loop(u32 worker_idx) {
    detail::tls_thread_index() = worker_idx;
    for (;;) {
        if (try_execute_one(worker_idx)) {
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
    detail::tls_thread_index() = 0;
}

JobSystem::JobSystem(u32 worker_count) : impl_(std::make_unique<Impl>(worker_count)) {}

JobSystem::~JobSystem() = default;

u32 JobSystem::worker_count() const noexcept {
    return impl_->num_workers;
}

u32 JobSystem::total_threads() const noexcept {
    return impl_->num_workers + 1u;
}

u32 JobSystem::current_thread_index() noexcept {
    return detail::tls_thread_index();
}

} // namespace core
