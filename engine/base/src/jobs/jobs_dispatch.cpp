#include "jobs_internal.hpp"

#include <algorithm>
#include <utility>

namespace core {

namespace {

std::atomic<TraceBeginHook> g_trace_begin{nullptr};
std::atomic<TraceEndHook> g_trace_end{nullptr};

} // namespace

void JobSystem::add_task_set(TaskSet* task) {
    if (task == nullptr || task->set_size == 0) return;

    const u32 min_r = task->min_range == 0 ? 1u : task->min_range;
    const u32 total_threads_count = total_threads();
    const u32 max_chunks = std::max(1u, total_threads_count * 4u);
    const u32 chunk_size = std::max(min_r, (task->set_size + max_chunks - 1u) / max_chunks);
    const u32 num_chunks = (task->set_size + chunk_size - 1u) / chunk_size;

    task->remaining_chunks_.store(num_chunks, std::memory_order_release);

    const u32 self = detail::tls_thread_index();
    for (u32 i = 0; i < num_chunks; ++i) {
        const u32 start = i * chunk_size;
        const u32 end = std::min(task->set_size, start + chunk_size);
        const u32 target_q =
            (self > 0 && self <= impl_->num_workers && num_chunks == 1)
                ? (self - 1)
                : (impl_->next_push_queue.fetch_add(1, std::memory_order_relaxed) % impl_->num_workers);

        detail::WorkerQueue& q = *impl_->queues[target_q];
        {
            std::scoped_lock lock(q.mutex);
            q.chunks.push_back(detail::WorkChunk{task, start, end, {}});
            impl_->pending_chunks.fetch_add(1, std::memory_order_release);
        }
    }

    {
        std::scoped_lock lock(impl_->state_mtx);
    }
    if (num_chunks == 1) {
        impl_->state_cv.notify_one();
    } else {
        impl_->state_cv.notify_all();
    }
}

void JobSystem::submit_async(AsyncTaskFn fn) {
    if (!fn) return;
    const u32 target_q = impl_->next_push_queue.fetch_add(1, std::memory_order_relaxed) % impl_->num_workers;
    detail::WorkerQueue& q = *impl_->queues[target_q];
    {
        std::scoped_lock lock(q.mutex);
        q.chunks.push_back(detail::WorkChunk{nullptr, 0, 0, std::move(fn)});
        impl_->pending_chunks.fetch_add(1, std::memory_order_release);
    }
    {
        std::scoped_lock lock(impl_->state_mtx);
    }
    impl_->state_cv.notify_one();
}

void JobSystem::wait_for_task(const TaskSet* task) {
    if (task == nullptr) return;
    const u32 self = detail::tls_thread_index();

    while (task->remaining_chunks_.load(std::memory_order_acquire) > 0) {
        if (impl_->try_execute_one(self)) {
            continue;
        }
        std::unique_lock lock(impl_->state_mtx);
        impl_->state_cv.wait(lock, [this, task, self] {
            return task->remaining_chunks_.load(std::memory_order_acquire) == 0 ||
                   impl_->pending_chunks.load(std::memory_order_acquire) > 0 ||
                   impl_->pending_pinned[self].load(std::memory_order_acquire) > 0 ||
                   impl_->stopping.load(std::memory_order_acquire);
        });
    }
}

void JobSystem::add_pinned_task(PinnedTask* task) {
    if (task == nullptr) return;
    const u32 target = task->thread_num < total_threads() ? task->thread_num : 0u;
    task->completed_.store(false, std::memory_order_release);

    {
        detail::PinnedQueue& pq = *impl_->pinned_queues[target];
        std::scoped_lock lock(pq.mutex);
        pq.tasks.push_back(task);
        impl_->pending_pinned[target].fetch_add(1, std::memory_order_release);
    }
    {
        std::scoped_lock lock(impl_->state_mtx);
    }
    impl_->state_cv.notify_all();
}

void JobSystem::run_pinned_tasks() {
    const u32 self = detail::tls_thread_index();
    PinnedTask* task = nullptr;
    while (impl_->pop_pinned(self, task)) {
        task->execute();
        {
            std::scoped_lock lock(impl_->state_mtx);
            task->completed_.store(true, std::memory_order_release);
        }
        impl_->state_cv.notify_all();
    }
}

void JobSystem::wait_for_pinned_task(const PinnedTask* task) {
    if (task == nullptr) return;
    const u32 self = detail::tls_thread_index();

    while (!task->completed_.load(std::memory_order_acquire)) {
        run_pinned_tasks();
        if (task->completed_.load(std::memory_order_acquire)) break;
        if (impl_->try_execute_one(self)) continue;

        std::unique_lock lock(impl_->state_mtx);
        impl_->state_cv.wait(lock, [this, task, self] {
            return task->completed_.load(std::memory_order_acquire) ||
                   impl_->pending_chunks.load(std::memory_order_acquire) > 0 ||
                   impl_->pending_pinned[self].load(std::memory_order_acquire) > 0 ||
                   impl_->stopping.load(std::memory_order_acquire);
        });
    }
}

// --- TraceZone ---

void set_trace_hooks(TraceBeginHook on_begin, TraceEndHook on_end) noexcept {
    g_trace_begin.store(on_begin, std::memory_order_release);
    g_trace_end.store(on_end, std::memory_order_release);
}

TraceZone::TraceZone(cstr name) noexcept {
    const TraceBeginHook begin = g_trace_begin.load(std::memory_order_acquire);
    if (begin != nullptr) {
        begin(name);
        active_ = true;
    }
}

TraceZone::~TraceZone() noexcept {
    if (active_) {
        const TraceEndHook end = g_trace_end.load(std::memory_order_acquire);
        if (end != nullptr) {
            end();
        }
    }
}

} // namespace core
