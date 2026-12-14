#include <engine/core/arena.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/strings.hpp>

#include <atomic>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace engine::core;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

std::atomic<u32> g_log_count{0};
std::atomic<u32> g_trace_begins{0};
std::atomic<u32> g_trace_ends{0};

void test_log_sink(LogLevel, ZStrView, ZStrView) {
    g_log_count.fetch_add(1, std::memory_order_relaxed);
}

void test_trace_begin(cstr) {
    g_trace_begins.fetch_add(1, std::memory_order_relaxed);
}

void test_trace_end() {
    g_trace_ends.fetch_add(1, std::memory_order_relaxed);
}

void test_parallel_for_and_pinned() {
    JobSystem jobs{4};
    check(jobs.worker_count() == 4 && jobs.total_threads() == 5, "JobSystem worker count mismatch");

    constexpr u32 kCount = 4096;
    std::vector<u32> out(kCount, 0);

    jobs.parallel_for(kCount, 32, [&](u32 start, u32 end, u32) {
        for (u32 i = start; i < end; ++i) {
            out[i] = i * 2u + 1u;
        }
    });

    for (u32 i = 0; i < kCount; ++i) {
        check(out[i] == i * 2u + 1u, "parallel_for result mismatch");
    }

    // PinnedTask on worker 1
    struct WorkerPinned final : PinnedTask {
        std::atomic<u32> ran_on{999};
        explicit WorkerPinned(u32 t) : PinnedTask(t) {}
        void execute() override { ran_on.store(thread_num, std::memory_order_release); }
    };
    WorkerPinned wp{1};
    jobs.add_pinned_task(&wp);
    jobs.wait_for_pinned_task(&wp);
    check(wp.is_complete() && wp.ran_on.load() == 1, "worker PinnedTask failed");

    // PinnedTask on main thread (thread 0)
    struct MainPinned final : PinnedTask {
        bool ran = false;
        MainPinned() : PinnedTask(0) {}
        void execute() override { ran = true; }
    };
    MainPinned mp{};
    jobs.add_pinned_task(&mp);
    jobs.run_pinned_tasks();
    check(mp.is_complete() && mp.ran, "main PinnedTask failed");
}

void test_nested_wait_for_task() {
    // Test with 1 worker to prove nested wait_for_task cannot deadlock.
    JobSystem jobs{1};

    constexpr u32 kOuter = 16;
    constexpr u32 kInner = 64;
    std::vector<u64> sums(kOuter, 0);

    jobs.parallel_for(kOuter, 1, [&](u32 o_start, u32 o_end, u32) {
        for (u32 o = o_start; o < o_end; ++o) {
            std::atomic<u64> partial{0};
            jobs.parallel_for(kInner, 8, [&](u32 i_start, u32 i_end, u32) {
                u64 local = 0;
                for (u32 i = i_start; i < i_end; ++i) {
                    local += u64{o + 1} * u64{i + 1};
                }
                partial.fetch_add(local, std::memory_order_relaxed);
            });
            sums[o] = partial.load(std::memory_order_acquire);
        }
    });

    const u64 inner_sum = u64{kInner} * u64{kInner + 1} / 2u;
    for (u32 o = 0; o < kOuter; ++o) {
        check(sums[o] == u64{o + 1} * inner_sum, "nested wait_for_task sum mismatch");
    }
}

void test_concurrent_scratch_and_interner_stress() {
    JobSystem jobs{4};
    StringInterner interner{usize{8} * 1024 * 1024};

    constexpr u32 kTasks = 512;
    std::atomic<bool> failed{false};

    jobs.parallel_for(kTasks, 4, [&](u32 start, u32 end, u32) {
        for (u32 i = start; i < end; ++i) {
            ScratchGuard s1 = acquire_scratch();
            const std::array<const IVirtualArena*, 1> conflicts{&s1.arena()};
            ScratchGuard s2 = acquire_scratch(conflicts);
            if (&s1.arena() == &s2.arena()) {
                failed.store(true, std::memory_order_relaxed);
                return;
            }

            const std::string key = "job_stress_key_" + std::to_string(i % 64u);
            const ZStrView copied = s1.arena().dup_string(key);
            const StrId id = interner.intern(copied.view());
            const ZStrView resolved = interner.resolve(id);
            if (resolved.view() != key) {
                failed.store(true, std::memory_order_relaxed);
                return;
            }
        }
    });

    check(!failed.load(), "concurrent scratch + interner stress failed");
    check(interner.count() == 64u, "concurrent stress interner count mismatch");
}

void test_log_and_trace_macros() {
    set_log_sink(&test_log_sink);
    set_log_level(LogLevel::Warn);
    ENGINE_LOG_INFO("jobs", "filtered_out");
    ENGINE_LOG_WARN("jobs", "emitted_warn");
    ENGINE_LOG_ERROR("jobs", "emitted_error");
    check(g_log_count.load() == 2u, "log level filtering or sink count mismatch");
    set_log_sink(nullptr);
    set_log_level(LogLevel::Info);

    set_trace_hooks(&test_trace_begin, &test_trace_end);
    {
        ENGINE_TRACE_ZONE("outer_zone");
        {
            ENGINE_TRACE_ZONE("inner_zone");
        }
    }
    set_trace_hooks(nullptr, nullptr);
    check(g_trace_begins.load() == 2u && g_trace_ends.load() == 2u, "TraceZone hooks mismatch");
}

} // namespace

int main() {
    try {
        test_parallel_for_and_pinned();
        test_nested_wait_for_task();
        test_concurrent_scratch_and_interner_stress();
        test_log_and_trace_macros();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
