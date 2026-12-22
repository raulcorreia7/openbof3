#include <engine/base/jobs.hpp>

#include <atomic>
#include <deque>
#include <utility>

namespace core {

namespace {

std::atomic<TraceBeginHook> g_trace_begin{nullptr};
std::atomic<TraceEndHook> g_trace_end{nullptr};

} // namespace

struct JobSystem::Impl {
    std::deque<PinnedTask*> pinned;
};

JobSystem::JobSystem(u32 /*worker_count*/) : impl_(std::make_unique<Impl>()) {}

JobSystem::~JobSystem() = default;

u32 JobSystem::worker_count() const noexcept {
    return 0u;
}

u32 JobSystem::total_threads() const noexcept {
    return 1u;
}

u32 JobSystem::current_thread_index() noexcept {
    return 0u;
}

void JobSystem::add_task_set(TaskSet* task) {
    if (task == nullptr || task->set_size == 0) return;
    task->remaining_chunks_.store(1u, std::memory_order_release);
    task->execute_range(0u, task->set_size, 0u);
    task->remaining_chunks_.store(0u, std::memory_order_release);
}

void JobSystem::wait_for_task(const TaskSet* /*task*/) {}

void JobSystem::submit_async(AsyncTaskFn fn) {
    if (fn) fn(0u);
}

void JobSystem::add_pinned_task(PinnedTask* task) {
    if (task == nullptr) return;
    task->completed_.store(false, std::memory_order_release);
    impl_->pinned.push_back(task);
}

void JobSystem::run_pinned_tasks() {
    while (!impl_->pinned.empty()) {
        PinnedTask* task = impl_->pinned.front();
        impl_->pinned.pop_front();
        if (task != nullptr) {
            task->execute();
            task->completed_.store(true, std::memory_order_release);
        }
    }
}

void JobSystem::wait_for_pinned_task(const PinnedTask* /*task*/) {
    run_pinned_tasks();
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

} // namespace core
