#include <engine/core/jobs/jobs.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/strings.hpp>

#include <atomic>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <vector>

namespace {

using namespace core;

std::atomic<u32> g_log_count{0};
std::atomic<u32> g_trace_begins{0};
std::atomic<u32> g_trace_ends{0};

void TestLogSink(const LogRecord&, void*) {
    g_log_count.fetch_add(1, std::memory_order_relaxed);
}

void TestTraceBegin(cstr) {
    g_trace_begins.fetch_add(1, std::memory_order_relaxed);
}

void TestTraceEnd() {
    g_trace_ends.fetch_add(1, std::memory_order_relaxed);
}

TEST_CASE("jobs: test_parallel_for_and_pinned") {
    JobSystem jobs{4};
    REQUIRE_MESSAGE((jobs.WorkerCount() == 4 && jobs.TotalThreads() == 5), "JobSystem worker count mismatch");

    constexpr u32 kCount = 4096;
    std::vector<u32> out(kCount, 0);

    jobs.ParallelFor(kCount, 32, [&](u32 start, u32 end, u32) {
        for (u32 i = start; i < end; ++i) {
            out[i] = i * 2u + 1u;
        }
    });

    for (u32 i = 0; i < kCount; ++i) {
        REQUIRE_MESSAGE(out[i] == i * 2u + 1u, "parallel_for result mismatch");
    }

    // PinnedTask on worker 1
    struct WorkerPinned final : PinnedTask {
        std::atomic<u32> ran_on{999};
        explicit WorkerPinned(u32 t) : PinnedTask(t) {}
        void Execute() override { ran_on.store(thread_num, std::memory_order_release); }
    };
    WorkerPinned wp{1};
    jobs.AddPinnedTask(&wp);
    jobs.WaitForPinnedTask(&wp);
    REQUIRE_MESSAGE((wp.IsComplete() && wp.ran_on.load() == 1), "worker PinnedTask failed");

    // PinnedTask on main thread (thread 0)
    struct MainPinned final : PinnedTask {
        bool ran = false;
        MainPinned() : PinnedTask(0) {}
        void Execute() override { ran = true; }
    };
    MainPinned mp{};
    jobs.AddPinnedTask(&mp);
    jobs.RunPinnedTasks();
    REQUIRE_MESSAGE((mp.IsComplete() && mp.ran), "main PinnedTask failed");
}

TEST_CASE("jobs: test_nested_wait_for_task") {
    // Test with 1 worker to prove nested wait_for_task cannot deadlock.
    JobSystem jobs{1};

    constexpr u32 kOuter = 16;
    constexpr u32 kInner = 64;
    std::vector<u64> sums(kOuter, 0);

    jobs.ParallelFor(kOuter, 1, [&](u32 o_start, u32 o_end, u32) {
        for (u32 o = o_start; o < o_end; ++o) {
            std::atomic<u64> partial{0};
            jobs.ParallelFor(kInner, 8, [&](u32 i_start, u32 i_end, u32) {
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
        REQUIRE_MESSAGE(sums[o] == u64{o + 1} * inner_sum, "nested wait_for_task sum mismatch");
    }
}

TEST_CASE("jobs: test_concurrent_scratch_and_interner_stress") {
    JobSystem jobs{4};
    StringInterner interner{usize{8} * 1024 * 1024};

    constexpr u32 kTasks = 512;
    std::atomic<bool> failed{false};

    jobs.ParallelFor(kTasks, 4, [&](u32 start, u32 end, u32) {
        for (u32 i = start; i < end; ++i) {
            ScratchGuard s1 = AcquireScratch();
            const std::array<const VirtualArena*, 1> conflicts{&s1.Arena()};
            ScratchGuard s2 = AcquireScratch(conflicts);
            if (&s1.Arena() == &s2.Arena()) {
                failed.store(true, std::memory_order_relaxed);
                return;
            }

            const std::string key = "job_stress_key_" + std::to_string(i % 64u);
            const ZStrView copied = s1.Arena().DupString(key);
            const StrID id = interner.Intern(copied.View());
            const ZStrView resolved = interner.Resolve(id);
            if (resolved.View() != key) {
                failed.store(true, std::memory_order_relaxed);
                return;
            }
        }
    });

    REQUIRE_MESSAGE(!failed.load(), "concurrent scratch + interner stress failed");
    REQUIRE_MESSAGE(interner.Count() == 64u, "concurrent stress interner count mismatch");
}

TEST_CASE("jobs: test_log_and_trace_macros") {
    SetStructuredLogSink(&TestLogSink, nullptr);
    SetLogLevel(LogLevel::Warn);
    ENGINE_LOG_INFO("jobs", "filtered_out");
    ENGINE_LOG_WARN("jobs", "emitted_warn");
    ENGINE_LOG_ERROR("jobs", "emitted_error");
    REQUIRE_MESSAGE(g_log_count.load() == 2u, "log level filtering or sink count mismatch");
    SetStructuredLogSink(nullptr, nullptr);
    SetLogLevel(LogLevel::Info);

    SetTraceHooks(&TestTraceBegin, &TestTraceEnd);
    {
        ENGINE_TRACE_ZONE("outer_zone");
        {
            ENGINE_TRACE_ZONE("inner_zone");
        }
    }
    SetTraceHooks(nullptr, nullptr);
    REQUIRE_MESSAGE((g_trace_begins.load() == 2u && g_trace_ends.load() == 2u), "TraceZone hooks mismatch");
}

TEST_CASE("jobs: test_u32_range_no_wrap_and_foreign_tls_safety") {
    // 1. Large u32 set_size near UINT32_MAX must partition without u32 overflow or start > end wrap.
    JobSystem jobs{4};
    constexpr u32 kMaxU32 = std::numeric_limits<u32>::max();
    struct RangeSumTask final : TaskSet {
        u32 max_threads = 0;
        std::atomic<u64> covered{0};
        std::atomic<bool> invalid{false};
        RangeSumTask(u32 count, u32 min_chunk, u32 threads) noexcept
            : TaskSet(count, min_chunk), max_threads(threads) {}
        void ExecuteRange(u32 start, u32 end, u32 tid) override {
            if (start >= end || end > set_size || tid >= max_threads) {
                invalid.store(true, std::memory_order_relaxed);
                return;
            }
            covered.fetch_add(u64{end} - u64{start}, std::memory_order_relaxed);
        }
    };

    RangeSumTask multi_chunk{kMaxU32, 0x4000'0000u, jobs.TotalThreads()};
    jobs.AddTaskSet(&multi_chunk);
    jobs.WaitForTask(&multi_chunk);
    CHECK_FALSE(multi_chunk.invalid.load());
    CHECK(multi_chunk.covered.load() == u64{kMaxU32});

    RangeSumTask single_chunk{kMaxU32, kMaxU32, jobs.TotalThreads()};
    jobs.AddTaskSet(&single_chunk);
    jobs.WaitForTask(&single_chunk);
    CHECK_FALSE(single_chunk.invalid.load());
    CHECK(single_chunk.covered.load() == u64{kMaxU32});

    // 2. Workers of a larger JobSystem (TLS index > inner.TotalThreads()) calling into a smaller JobSystem
    //    must not OOB-index inner's pending_pinned array or pass out-of-range thread indices.
    JobSystem outer{6};
    JobSystem inner{1};
    std::atomic<bool> foreign_failed{false};

    outer.ParallelFor(24u, 1u, [&](u32 start, u32 end, u32) {
        for (u32 i = start; i < end; ++i) {
            std::atomic<u32> sum{0};
            inner.ParallelFor(16u, 4u, [&](u32 s, u32 e, u32 tid) {
                if (tid >= inner.TotalThreads()) {
                    foreign_failed.store(true, std::memory_order_relaxed);
                }
                sum.fetch_add(e - s, std::memory_order_relaxed);
            });
            if (sum.load() != 16u) {
                foreign_failed.store(true, std::memory_order_relaxed);
            }

            struct InnerPinned final : PinnedTask {
                std::atomic<bool> ran{false};
                InnerPinned() : PinnedTask(1u) {}
                void Execute() override { ran.store(true, std::memory_order_release); }
            };
            InnerPinned pinned{};
            inner.AddPinnedTask(&pinned);
            inner.WaitForPinnedTask(&pinned);
            if (!pinned.ran.load(std::memory_order_acquire)) {
                foreign_failed.store(true, std::memory_order_relaxed);
            }
        }
    });
    CHECK_FALSE(foreign_failed.load());
}

} // namespace
