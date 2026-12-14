#include <engine/core/jobs.hpp>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace engine::core {

namespace {

thread_local u32 g_tls_thread_index = 0;

struct WorkChunk {
    TaskSet* task = nullptr;
    u32 start = 0;
    u32 end = 0;
    std::function<void(u32)> detached_fn{};
};

struct WorkerQueue {
    std::mutex mutex;
    std::deque<WorkChunk> chunks;
};

struct PinnedQueue {
    std::mutex mutex;
    std::deque<PinnedTask*> tasks;
};

std::atomic<LogSink> g_log_sink{nullptr};
std::atomic<u8> g_log_level{static_cast<u8>(LogLevel::Info)};
std::atomic<TraceBeginHook> g_trace_begin{nullptr};
std::atomic<TraceEndHook> g_trace_end{nullptr};

[[nodiscard]] cstr level_name(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Trace:
        return "TRACE";
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warn:
        return "WARN";
    case LogLevel::Error:
        return "ERROR";
    }
    return "INFO";
}

} // namespace

struct JobSystem::Impl {
    u32 num_workers = 1;
    std::vector<std::unique_ptr<WorkerQueue>> queues;
    std::vector<std::unique_ptr<PinnedQueue>> pinned_queues;
    std::vector<std::thread> workers;

    std::mutex state_mtx;
    std::condition_variable state_cv;
    std::atomic<u64> pending_chunks{0};
    std::unique_ptr<std::atomic<u64>[]> pending_pinned;
    std::atomic<bool> stopping{false};
    std::atomic<u32> next_push_queue{0};

    explicit Impl(u32 requested_workers) {
        if (requested_workers == 0) {
            const u32 hw = std::thread::hardware_concurrency();
            num_workers = hw > 1 ? hw - 1 : 1u;
        } else {
            num_workers = requested_workers;
        }

        queues.reserve(num_workers);
        for (u32 i = 0; i < num_workers; ++i) {
            queues.push_back(std::make_unique<WorkerQueue>());
        }

        pinned_queues.reserve(num_workers + 1);
        pending_pinned = std::make_unique<std::atomic<u64>[]>(num_workers + 1);
        for (u32 i = 0; i <= num_workers; ++i) {
            pinned_queues.push_back(std::make_unique<PinnedQueue>());
            pending_pinned[i].store(0, std::memory_order_relaxed);
        }

        workers.reserve(num_workers);
        for (u32 i = 0; i < num_workers; ++i) {
            workers.emplace_back([this, worker_idx = i + 1] { worker_loop(worker_idx); });
        }
    }

    ~Impl() {
        {
            std::scoped_lock lock(state_mtx);
            stopping.store(true, std::memory_order_release);
        }
        state_cv.notify_all();
        for (std::thread& t : workers) {
            if (t.joinable()) t.join();
        }
    }

    bool pop_local_chunk(u32 queue_idx, WorkChunk& out) {
        WorkerQueue& q = *queues[queue_idx];
        std::scoped_lock lock(q.mutex);
        if (q.chunks.empty()) return false;
        out = std::move(q.chunks.back());
        q.chunks.pop_back();
        pending_chunks.fetch_sub(1, std::memory_order_acq_rel);
        return true;
    }

    bool steal_chunk(u32 start_queue, WorkChunk& out) {
        for (u32 offset = 0; offset < num_workers; ++offset) {
            const u32 idx = (start_queue + offset) % num_workers;
            WorkerQueue& q = *queues[idx];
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

    bool pop_pinned(u32 thread_idx, PinnedTask*& out) {
        if (thread_idx >= pinned_queues.size()) return false;
        PinnedQueue& pq = *pinned_queues[thread_idx];
        std::scoped_lock lock(pq.mutex);
        if (pq.tasks.empty()) return false;
        out = pq.tasks.front();
        pq.tasks.pop_front();
        pending_pinned[thread_idx].fetch_sub(1, std::memory_order_acq_rel);
        return true;
    }

    bool try_execute_one(u32 thread_idx) {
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

        WorkChunk chunk{};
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

    void worker_loop(u32 worker_idx) {
        g_tls_thread_index = worker_idx;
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
        g_tls_thread_index = 0;
    }
};

JobSystem::JobSystem(u32 worker_count) : impl_(std::make_unique<Impl>(worker_count)) {}

JobSystem::~JobSystem() = default;

u32 JobSystem::worker_count() const noexcept {
    return impl_->num_workers;
}

u32 JobSystem::total_threads() const noexcept {
    return impl_->num_workers + 1u;
}

u32 JobSystem::current_thread_index() noexcept {
    return g_tls_thread_index;
}

void JobSystem::add_task_set(TaskSet* task) {
    if (task == nullptr || task->set_size == 0) return;

    const u32 min_r = task->min_range == 0 ? 1u : task->min_range;
    const u32 total_threads_count = total_threads();
    const u32 max_chunks = std::max(1u, total_threads_count * 4u);
    const u32 chunk_size = std::max(min_r, (task->set_size + max_chunks - 1u) / max_chunks);
    const u32 num_chunks = (task->set_size + chunk_size - 1u) / chunk_size;

    task->remaining_chunks_.store(num_chunks, std::memory_order_release);

    const u32 self = g_tls_thread_index;
    for (u32 i = 0; i < num_chunks; ++i) {
        const u32 start = i * chunk_size;
        const u32 end = std::min(task->set_size, start + chunk_size);
        const u32 target_q =
            (self > 0 && self <= impl_->num_workers && num_chunks == 1)
                ? (self - 1)
                : (impl_->next_push_queue.fetch_add(1, std::memory_order_relaxed) % impl_->num_workers);

        WorkerQueue& q = *impl_->queues[target_q];
        {
            std::scoped_lock lock(q.mutex);
            q.chunks.push_back(WorkChunk{task, start, end, {}});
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

void JobSystem::submit_async(std::function<void(u32 thread_num)> fn) {
    if (!fn) return;
    const u32 target_q = impl_->next_push_queue.fetch_add(1, std::memory_order_relaxed) % impl_->num_workers;
    WorkerQueue& q = *impl_->queues[target_q];
    {
        std::scoped_lock lock(q.mutex);
        q.chunks.push_back(WorkChunk{nullptr, 0, 0, std::move(fn)});
        impl_->pending_chunks.fetch_add(1, std::memory_order_release);
    }
    {
        std::scoped_lock lock(impl_->state_mtx);
    }
    impl_->state_cv.notify_one();
}

void JobSystem::wait_for_task(const TaskSet* task) {
    if (task == nullptr) return;
    const u32 self = g_tls_thread_index;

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
        PinnedQueue& pq = *impl_->pinned_queues[target];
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
    const u32 self = g_tls_thread_index;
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
    const u32 self = g_tls_thread_index;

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

// --- Logging & TraceZone ---

void set_log_sink(LogSink sink) noexcept {
    g_log_sink.store(sink, std::memory_order_release);
}

void set_log_level(LogLevel min_level) noexcept {
    g_log_level.store(static_cast<u8>(min_level), std::memory_order_release);
}

LogLevel get_log_level() noexcept {
    return static_cast<LogLevel>(g_log_level.load(std::memory_order_acquire));
}

void log_message(LogLevel level, ZStrView category, StrView message) noexcept {
    if (static_cast<u8>(level) < g_log_level.load(std::memory_order_acquire)) {
        return;
    }
    const LogSink sink = g_log_sink.load(std::memory_order_acquire);
    if (sink != nullptr) {
        SmallStr<512> stack_buf{};
        if (stack_buf.assign(message)) {
            sink(level, category, stack_buf.zview());
            return;
        }
        try {
            std::string heap_buf(message);
            sink(level, category, ZStrView{heap_buf});
        } catch (...) {
            // Fallback to stderr on heap allocation failure to honor noexcept contract.
            std::fputs("[log] heap allocation failed\n", stderr);
        }
        return;
    }
    std::fprintf(stderr, "[%s] [%.*s] %.*s\n", level_name(level), static_cast<int>(category.size()), category.data(),
                 static_cast<int>(message.size()), message.data());
}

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

} // namespace engine::core
