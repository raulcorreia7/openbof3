#include "internal.hpp"

#include <algorithm>
#include <utility>

namespace core {

namespace {

struct JobTraceHooks {
    std::atomic<TraceBeginHook> begin{nullptr};
    std::atomic<TraceEndHook> end{nullptr};
};

JobTraceHooks g_trace_hooks{};

} // namespace

void JobSystem::AddTaskSet(TaskSet* task) {
    if (task == nullptr || task->set_size == 0u) return;

    const u32 self = m_impl->LocalThreadSlot();
    if (m_impl->num_workers == 0u) {
        task->m_remaining_chunks.store(0u, std::memory_order_release);
        task->ExecuteRange(0u, task->set_size, self <= m_impl->num_workers ? self : 0u);
        return;
    }

    const u64 set_size = task->set_size;
    const u64 min_r = task->min_range == 0u ? 1ull : u64{task->min_range};
    const u64 total_threads_count = TotalThreads();
    const u64 max_chunks = std::max<u64>(1ull, total_threads_count * 4ull);
    const u64 chunk_size = std::max<u64>(min_r, (set_size + max_chunks - 1ull) / max_chunks);
    const u64 num_chunks_u64 = (set_size + chunk_size - 1ull) / chunk_size;
    const auto num_chunks = static_cast<u32>(num_chunks_u64);

    task->m_remaining_chunks.store(num_chunks, std::memory_order_release);

    for (u64 i = 0u; i < num_chunks_u64; ++i) {
        const u64 start_u64 = i * chunk_size;
        const u64 end_u64 = std::min<u64>(set_size, start_u64 + chunk_size);
        const auto start = static_cast<u32>(start_u64);
        const auto end = static_cast<u32>(end_u64);
        const u32 target_q =
            (self > 0u && self <= m_impl->num_workers && num_chunks == 1u)
                ? (self - 1u)
                : (m_impl->next_push_queue.fetch_add(1u, std::memory_order_relaxed) % m_impl->num_workers);

        detail::WorkerQueue& q = *m_impl->queues[target_q];
        {
            std::scoped_lock lock(q.mutex);
            q.chunks.push_back(detail::WorkChunk{task, start, end, {}});
            m_impl->pending_chunks.fetch_add(1u, std::memory_order_release);
        }
    }

    {
        std::scoped_lock lock(m_impl->state_mtx);
    }
    if (num_chunks == 1u) {
        m_impl->state_cv.notify_one();
    } else {
        m_impl->state_cv.notify_all();
    }
}

void JobSystem::SubmitAsync(AsyncTaskFn fn) {
    if (!fn) return;
    if (m_impl->num_workers == 0u) {
        const u32 self = m_impl->LocalThreadSlot();
        fn(self <= m_impl->num_workers ? self : 0u);
        return;
    }
    const u32 target_q = m_impl->next_push_queue.fetch_add(1, std::memory_order_relaxed) % m_impl->num_workers;
    detail::WorkerQueue& q = *m_impl->queues[target_q];
    {
        std::scoped_lock lock(q.mutex);
        q.chunks.push_back(detail::WorkChunk{nullptr, 0, 0, std::move(fn)});
        m_impl->pending_chunks.fetch_add(1, std::memory_order_release);
    }
    {
        std::scoped_lock lock(m_impl->state_mtx);
    }
    m_impl->state_cv.notify_one();
}

void JobSystem::WaitForTask(const TaskSet* task) {
    if (task == nullptr) return;
    const u32 self = m_impl->LocalThreadSlot();

    while (task->m_remaining_chunks.load(std::memory_order_acquire) > 0u) {
        if (m_impl->TryExecuteOne(self)) {
            continue;
        }
        std::unique_lock lock(m_impl->state_mtx);
        m_impl->state_cv.wait(lock, [this, task, self] {
            return task->m_remaining_chunks.load(std::memory_order_acquire) == 0u ||
                   m_impl->pending_chunks.load(std::memory_order_acquire) > 0u || m_impl->HasPendingPinned(self) ||
                   m_impl->stopping.load(std::memory_order_acquire);
        });
    }
}

void JobSystem::AddPinnedTask(PinnedTask* task) {
    if (task == nullptr) return;
    const u32 target = task->thread_num < TotalThreads() ? task->thread_num : 0u;
    task->m_completed.store(false, std::memory_order_release);

    {
        detail::PinnedQueue& pq = *m_impl->pinned_queues[target];
        std::scoped_lock lock(pq.mutex);
        pq.tasks.push_back(task);
        m_impl->pending_pinned[target].fetch_add(1, std::memory_order_release);
    }
    {
        std::scoped_lock lock(m_impl->state_mtx);
    }
    m_impl->state_cv.notify_all();
}

void JobSystem::RunPinnedTasks() {
    const u32 self = m_impl->LocalThreadSlot();
    PinnedTask* task = nullptr;
    while (m_impl->PopPinned(self, task)) {
        task->Execute();
        {
            std::scoped_lock lock(m_impl->state_mtx);
            task->m_completed.store(true, std::memory_order_release);
        }
        m_impl->state_cv.notify_all();
    }
}

void JobSystem::WaitForPinnedTask(const PinnedTask* task) {
    if (task == nullptr) return;
    const u32 self = m_impl->LocalThreadSlot();

    while (!task->m_completed.load(std::memory_order_acquire)) {
        RunPinnedTasks();
        if (task->m_completed.load(std::memory_order_acquire)) break;
        if (m_impl->TryExecuteOne(self)) continue;

        std::unique_lock lock(m_impl->state_mtx);
        m_impl->state_cv.wait(lock, [this, task, self] {
            return task->m_completed.load(std::memory_order_acquire) ||
                   m_impl->pending_chunks.load(std::memory_order_acquire) > 0u || m_impl->HasPendingPinned(self) ||
                   m_impl->stopping.load(std::memory_order_acquire);
        });
    }
}

// --- TraceZone ---

void SetTraceHooks(TraceBeginHook on_begin, TraceEndHook on_end) noexcept {
    g_trace_hooks.begin.store(on_begin, std::memory_order_release);
    g_trace_hooks.end.store(on_end, std::memory_order_release);
}

TraceZone::TraceZone(cstr name) noexcept {
    const TraceBeginHook begin = g_trace_hooks.begin.load(std::memory_order_acquire);
    if (begin != nullptr) {
        begin(name);
        m_active = true;
    }
}

TraceZone::~TraceZone() noexcept {
    if (m_active) {
        const TraceEndHook end = g_trace_hooks.end.load(std::memory_order_acquire);
        if (end != nullptr) {
            end();
        }
    }
}

} // namespace core
