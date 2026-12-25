#include <engine/core/jobs/jobs.hpp>

#include <atomic>
#include <deque>
#include <utility>

namespace core {

namespace {

struct JobTraceHooks {
    std::atomic<TraceBeginHook> begin{nullptr};
    std::atomic<TraceEndHook> end{nullptr};
};

JobTraceHooks g_trace_hooks{};

} // namespace

struct JobSystem::Impl {
    std::deque<PinnedTask*> pinned;
};

JobSystem::JobSystem(u32 /*worker_count*/) : m_impl(std::make_unique<Impl>()) {}

JobSystem::~JobSystem() = default;

u32 JobSystem::WorkerCount() const noexcept {
    return 0u;
}

u32 JobSystem::TotalThreads() const noexcept {
    return 1u;
}

u32 JobSystem::CurrentThreadIndex() noexcept {
    return 0u;
}

void JobSystem::AddTaskSet(TaskSet* task) {
    if (task == nullptr || task->set_size == 0) return;
    task->m_remaining_chunks.store(1u, std::memory_order_release);
    task->ExecuteRange(0u, task->set_size, 0u);
    task->m_remaining_chunks.store(0u, std::memory_order_release);
}

void JobSystem::WaitForTask(const TaskSet* /*task*/) {}

void JobSystem::SubmitAsync(AsyncTaskFn fn) {
    if (fn) fn(0u);
}

void JobSystem::AddPinnedTask(PinnedTask* task) {
    if (task == nullptr) return;
    task->m_completed.store(false, std::memory_order_release);
    m_impl->pinned.push_back(task);
}

void JobSystem::RunPinnedTasks() {
    while (!m_impl->pinned.empty()) {
        PinnedTask* task = m_impl->pinned.front();
        m_impl->pinned.pop_front();
        if (task != nullptr) {
            task->Execute();
            task->m_completed.store(true, std::memory_order_release);
        }
    }
}

void JobSystem::WaitForPinnedTask(const PinnedTask* /*task*/) {
    RunPinnedTasks();
}

void set_trace_hooks(TraceBeginHook on_begin, TraceEndHook on_end) noexcept {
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
