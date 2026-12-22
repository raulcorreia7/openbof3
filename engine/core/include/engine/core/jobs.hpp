#pragma once

// Deterministic work-stealing JobSystem, lightweight Log, and TraceZone primitives.

#include <engine/core/log.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <atomic>
#include <functional>
#include <memory>
#include <utility>

namespace engine::core {

using namespace engine::types;

class JobSystem;

class TaskSet {
public:
    u32 set_size = 1;
    u32 min_range = 1;

    TaskSet() noexcept = default;
    explicit TaskSet(u32 count, u32 min_chunk = 1) noexcept : set_size(count), min_range(min_chunk) {}
    virtual ~TaskSet() = default;

    TaskSet(const TaskSet&) = delete;
    TaskSet& operator=(const TaskSet&) = delete;

    virtual void execute_range(u32 start, u32 end, u32 thread_num) = 0;

    [[nodiscard]] bool is_complete() const noexcept { return remaining_chunks_.load(std::memory_order_acquire) == 0; }

private:
    friend class JobSystem;
    std::atomic<u32> remaining_chunks_{0};
};

class PinnedTask {
public:
    u32 thread_num = 0;

    PinnedTask() noexcept = default;
    explicit PinnedTask(u32 target_thread) noexcept : thread_num(target_thread) {}
    virtual ~PinnedTask() = default;

    PinnedTask(const PinnedTask&) = delete;
    PinnedTask& operator=(const PinnedTask&) = delete;

    virtual void execute() = 0;

    [[nodiscard]] bool is_complete() const noexcept { return completed_.load(std::memory_order_acquire); }

private:
    friend class JobSystem;
    std::atomic<bool> completed_{true};
};

class JobSystem {
public:
    // worker_count == 0 selects std::max(1u, hardware_concurrency - 1).
    explicit JobSystem(u32 worker_count = 0);
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    [[nodiscard]] u32 worker_count() const noexcept;
    [[nodiscard]] u32 total_threads() const noexcept;
    [[nodiscard]] static u32 current_thread_index() noexcept;

    void add_task_set(TaskSet* task);
    void wait_for_task(const TaskSet* task);
    void submit_async(std::move_only_function<void(u32 thread_num)> fn);

    void add_pinned_task(PinnedTask* task);
    void run_pinned_tasks();
    void wait_for_pinned_task(const PinnedTask* task);

    template <class Fn> void parallel_for(u32 count, u32 min_range, Fn&& fn) {
        if (count == 0) return;

        struct FnTaskSet final : TaskSet {
            Fn& callback;
            FnTaskSet(u32 n, u32 min_r, Fn& cb) noexcept : TaskSet(n, min_r), callback(cb) {}
            void execute_range(u32 start, u32 end, u32 thread_num) override { callback(start, end, thread_num); }
        };

        FnTaskSet task{count, min_range == 0 ? 1u : min_range, fn};
        add_task_set(&task);
        wait_for_task(&task);
    }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Lightweight RAII trace zone hook
using TraceBeginHook = void (*)(cstr name);
using TraceEndHook = void (*)();

void set_trace_hooks(TraceBeginHook on_begin, TraceEndHook on_end) noexcept;

class TraceZone {
public:
    explicit TraceZone(cstr name) noexcept;
    ~TraceZone() noexcept;

    TraceZone(const TraceZone&) = delete;
    TraceZone& operator=(const TraceZone&) = delete;

private:
    bool active_ = false;
};

} // namespace engine::core

#define ENGINE_TRACE_CONCAT_IMPL(a, b) a##b
#define ENGINE_TRACE_CONCAT(a, b) ENGINE_TRACE_CONCAT_IMPL(a, b)
#define ENGINE_TRACE_ZONE(name) ::engine::core::TraceZone ENGINE_TRACE_CONCAT(_engine_trace_zone_, __LINE__)(name)
