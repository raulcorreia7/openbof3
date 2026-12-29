#pragma once

// Deterministic work-stealing JobSystem, lightweight Log, and TraceZone primitives.

#include <engine/core/scalars.hpp>

#include <atomic>
#include <functional>
#include <memory>
#if !defined(__cpp_lib_move_only_function) || __cpp_lib_move_only_function < 202110L
  #include <concepts>
  #include <type_traits>
  #include <utility>
#endif

namespace core {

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

    virtual void ExecuteRange(u32 start, u32 end, u32 thread_num) = 0;

    [[nodiscard]] bool IsComplete() const noexcept { return m_remaining_chunks.load(std::memory_order_acquire) == 0; }

private:
    friend class JobSystem;
    std::atomic<u32> m_remaining_chunks{0};
};

class PinnedTask {
public:
    u32 thread_num = 0;

    PinnedTask() noexcept = default;
    explicit PinnedTask(u32 target_thread) noexcept : thread_num(target_thread) {}
    virtual ~PinnedTask() = default;

    PinnedTask(const PinnedTask&) = delete;
    PinnedTask& operator=(const PinnedTask&) = delete;

    virtual void Execute() = 0;

    [[nodiscard]] bool IsComplete() const noexcept { return m_completed.load(std::memory_order_acquire); }

private:
    friend class JobSystem;
    std::atomic<bool> m_completed{true};
};

#if defined(__cpp_lib_move_only_function) && __cpp_lib_move_only_function >= 202110L
using AsyncTaskFn = std::move_only_function<void(u32 thread_num)>;
#else
// Minimal move-only callable wrapper for standard libraries lacking C++23 std::move_only_function.
class AsyncTaskFn {
public:
    AsyncTaskFn() noexcept = default;
    AsyncTaskFn(std::nullptr_t) noexcept {}
    template <class Fn>
        requires(!std::same_as<std::decay_t<Fn>, AsyncTaskFn> && std::invocable<std::decay_t<Fn>&, u32>)
    AsyncTaskFn(Fn&& fn) : impl_(std::make_unique<Model<std::decay_t<Fn>>>(std::forward<Fn>(fn))) {}
    AsyncTaskFn(AsyncTaskFn&&) noexcept = default;
    AsyncTaskFn& operator=(AsyncTaskFn&&) noexcept = default;
    AsyncTaskFn(const AsyncTaskFn&) = delete;
    AsyncTaskFn& operator=(const AsyncTaskFn&) = delete;
    explicit operator bool() const noexcept { return impl_ != nullptr; }
    void operator()(u32 thread_num) { impl_->call(thread_num); }

private:
    struct Concept {
        virtual ~Concept() = default;
        virtual void call(u32 thread_num) = 0;
    };
    template <class Fn> struct Model final : Concept {
        Fn fn;
        explicit Model(Fn&& f) : fn(std::move(f)) {}
        void call(u32 thread_num) override { fn(thread_num); }
    };
    std::unique_ptr<Concept> impl_;
};
#endif

class JobSystem {
public:
    // worker_count == 0 selects std::max(1u, hardware_concurrency - 1).
    explicit JobSystem(u32 worker_count = 0);
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    [[nodiscard]] u32 WorkerCount() const noexcept;
    [[nodiscard]] u32 TotalThreads() const noexcept;
    [[nodiscard]] static u32 CurrentThreadIndex() noexcept;

    void AddTaskSet(TaskSet* task);
    void WaitForTask(const TaskSet* task);
    void SubmitAsync(AsyncTaskFn fn);

    void AddPinnedTask(PinnedTask* task);
    void RunPinnedTasks();
    void WaitForPinnedTask(const PinnedTask* task);

    template <class Fn> void ParallelFor(u32 count, u32 min_range, Fn&& fn) {
        if (count == 0) return;

        struct FnTaskSet final : TaskSet {
            Fn& callback;
            FnTaskSet(u32 n, u32 min_r, Fn& cb) noexcept : TaskSet(n, min_r), callback(cb) {}
            void ExecuteRange(u32 start, u32 end, u32 thread_num) override { callback(start, end, thread_num); }
        };

        FnTaskSet task{count, min_range == 0 ? 1u : min_range, fn};
        AddTaskSet(&task);
        WaitForTask(&task);
    }

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// Lightweight RAII trace zone hook
using TraceBeginHook = void (*)(cstr name);
using TraceEndHook = void (*)();

void SetTraceHooks(TraceBeginHook on_begin, TraceEndHook on_end) noexcept;

class TraceZone {
public:
    explicit TraceZone(cstr name) noexcept;
    ~TraceZone() noexcept;

    TraceZone(const TraceZone&) = delete;
    TraceZone& operator=(const TraceZone&) = delete;

private:
    bool m_active = false;
};

} // namespace core

#define ENGINE_TRACE_CONCAT_IMPL(a, b) a##b
#define ENGINE_TRACE_CONCAT(a, b) ENGINE_TRACE_CONCAT_IMPL(a, b)
#define ENGINE_TRACE_ZONE(name) ::core::TraceZone ENGINE_TRACE_CONCAT(_engine_trace_zone_, __LINE__)(name)
