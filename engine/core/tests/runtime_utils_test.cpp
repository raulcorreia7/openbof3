#include <engine/core/clock.hpp>
#include <engine/core/crash_report.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/hardware_caps.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/math/batch_simd.hpp>
#include <engine/core/math/pixel_simd.hpp>
#include <engine/core/math/primitives_3d.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/core/zip/mount.hpp>

#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace clock_section {

namespace {

using namespace std::chrono_literals;

TEST_CASE("clock: test_partitioned_elapsed") {
    core::FixedStepClock clock(9ms);
    core::u64 steps = 0;
    for (const auto elapsed : std::array{1ms, 17ms, 0ms, 2ms, 13ms}) {
        steps += clock.Advance(elapsed);
    }
    core::FixedStepClock combined(9ms);
    REQUIRE_MESSAGE((steps == 3 && steps == combined.Advance(33ms)), "partitioned steps differed");
    REQUIRE_MESSAGE((clock.Remainder() == 6ms && clock.Remainder() == combined.Remainder()),
                    "partitioned remainders differed");
    REQUIRE_MESSAGE(clock.StepDuration() == 9ms, "step duration was lost");
    REQUIRE_MESSAGE((clock.StepSeconds() > 0.0089 && clock.StepSeconds() < 0.0091), "step_seconds differed");
}

TEST_CASE("clock: test_large_elapsed") {
    constexpr auto kMaximum = std::chrono::nanoseconds::max();
    core::FixedStepClock clock(kMaximum);
    REQUIRE_MESSAGE(clock.Advance(kMaximum - 1ns) == 0, "large substep produced a full step");
    REQUIRE_MESSAGE(clock.Advance(kMaximum - 1ns) == 1, "large remainder overflowed");
    REQUIRE_MESSAGE(clock.Remainder() == kMaximum - 2ns, "large remainder differed");
    REQUIRE_MESSAGE((clock.Advance(2ns) == 1 && clock.Remainder() == 0ns), "exact step boundary differed");
}

template <class Function> void CheckRejected(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid duration was accepted");
}

TEST_CASE("clock: test_invalid_elapsed") {
    CheckRejected([] { core::FixedStepClock clock(0ns); });
    CheckRejected([] { core::FixedStepClock clock(-1ns); });
    core::FixedStepClock clock(3ns);
    REQUIRE_MESSAGE(clock.Advance(2ns) == 0, "substep produced a full step");
    CheckRejected([&clock] { clock.Advance(-1ns); });
    REQUIRE_MESSAGE(clock.Remainder() == 2ns, "invalid elapsed time changed the remainder");
}

TEST_CASE("clock: FrameClock clamps spiral-of-death deltas and stays monotonic") {
    const auto t0 = core::FrameClock::Clock::now();
    core::FrameClock frame_clock(t0);
    CHECK(frame_clock.MaxFrameDt() == doctest::Approx(0.25));

    // Normal 60Hz frame
    const core::f64 dt1 = frame_clock.Tick(t0 + 16ms);
    CHECK(dt1 == doctest::Approx(0.016));
    CHECK(frame_clock.FrameCount() == 1u);

    // Spiral-of-death spike (2 seconds) clamped to 0.25s
    const core::f64 dt2 = frame_clock.Tick(t0 + 2016ms);
    CHECK(dt2 == doctest::Approx(0.25));
    CHECK(frame_clock.LastDt() == doctest::Approx(0.25));
    CHECK(frame_clock.TotalSeconds() == doctest::Approx(0.266));

    // Non-monotonic / backward timestamp produces 0.0
    const core::f64 dt3 = frame_clock.Tick(t0 + 1000ms);
    CHECK(dt3 == doctest::Approx(0.0));

    // Reset clears last_dt and advances baseline
    frame_clock.Reset(t0 + 5000ms);
    CHECK(frame_clock.LastDt() == doctest::Approx(0.0));
    CHECK(frame_clock.Tick(t0 + 5010ms) == doctest::Approx(0.010));
}

TEST_CASE("clock: SleepPreciseNs and SleepPreciseUntil honor non-positive and short deadlines") {
    using Clock = std::chrono::steady_clock;
    // Non-positive durations and past deadlines must return promptly without blocking.
    const auto t_nop_start = Clock::now();
    core::SleepPreciseNs(0);
    core::SleepPreciseNs(-1000);
    core::SleepPreciseUntil(t_nop_start - 1ms);
    CHECK((Clock::now() - t_nop_start) < 50ms);

    // Short positive sleep reaches the requested target duration.
    const auto t_sleep_start = Clock::now();
    core::SleepPreciseNs(1'500'000);
    const auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t_sleep_start).count();
    CHECK(elapsed_ns >= 1'000'000);
    CHECK(elapsed_ns < 250'000'000);

    const auto target = Clock::now() + 2ms;
    core::SleepPreciseUntil(target);
    CHECK(Clock::now() >= target);
}

} // namespace

} // namespace clock_section

namespace jobs_section {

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

} // namespace jobs_section

namespace rng_section {

namespace {

using namespace core;
using namespace core::literals;

TEST_CASE("rng: test_xoshiro256pp") {
    Xoshiro256PlusPlus a{123456789ULL};
    Xoshiro256PlusPlus b{123456789ULL};
    for (int i = 0; i < 100; ++i) {
        REQUIRE_MESSAGE(a.NextU64() == b.NextU64(), "Xoshiro256PlusPlus determinism failed");
    }

    // Float and integer range checks
    for (int i = 0; i < 100; ++i) {
        const f64 d = a.NextF64();
        const f32 f = a.NextF32();
        const u64 r = a.Range(10, 20);
        REQUIRE_MESSAGE((d >= 0.0 && d < 1.0), "Xoshiro256PlusPlus next_f64 out of range");
        REQUIRE_MESSAGE((f >= 0.0f && f < 1.0f), "Xoshiro256PlusPlus next_f32 out of range");
        REQUIRE_MESSAGE((r >= 10 && r <= 20), "Xoshiro256PlusPlus range out of bounds");
    }

    // Degenerate and full-width range edge cases
    CHECK(a.Range(7u, 7u) == 7u);
    CHECK(a.Range(12u, 4u) == 12u);
    (void)a.Range(0u, std::numeric_limits<u64>::max());

    // All-zero state is normalized to non-zero in ctor and set_state()
    Xoshiro256PlusPlus from_zero_state{Xoshiro256PlusPlus::State{0, 0, 0, 0}};
    CHECK(from_zero_state.GetState() != Xoshiro256PlusPlus::State{0, 0, 0, 0});
    CHECK(from_zero_state.NextU64() != 0u);

    from_zero_state.SetState(Xoshiro256PlusPlus::State{0, 0, 0, 0});
    CHECK(from_zero_state.GetState() != Xoshiro256PlusPlus::State{0, 0, 0, 0});
    CHECK(from_zero_state.NextU64() != 0u);
}

TEST_CASE("rng: test_xoshiro256pp_state_serialization") {
    Xoshiro256PlusPlus orig{0xCAFEBABE12345678ULL};
    for (int i = 0; i < 17; ++i) {
        (void)orig.NextU64();
    }

    const Xoshiro256PlusPlus::State raw_state = orig.GetState();
    const Xoshiro256PlusPlus::SerializedState wire = orig.SerializeState();
    static_assert(Xoshiro256PlusPlus::kStateBytes == 32u);
    CHECK(wire.size() == 32u);

    // Verify canonical little-endian byte order for lane 0
    for (usize b = 0; b < 8; ++b) {
        CHECK(static_cast<u8>(wire[b]) == static_cast<u8>((raw_state[0] >> (b * 8u)) & 0xFFu));
    }

    std::array<u64, 64> expected{};
    for (u64& v : expected) v = orig.NextU64();

    // Roundtrip via from_bytes()
    const Opt<Xoshiro256PlusPlus> restored_opt = Xoshiro256PlusPlus::FromBytes(ByteSpan{wire});
    REQUIRE(restored_opt.has_value());
    Xoshiro256PlusPlus restored = *restored_opt;
    CHECK(restored.GetState() == raw_state);
    for (u64 v : expected) {
        REQUIRE(restored.NextU64() == v);
    }

    // Roundtrip via deserialize_state()
    Xoshiro256PlusPlus target{999ULL};
    REQUIRE(target.DeserializeState(ByteSpan{wire}));
    for (u64 v : expected) {
        REQUIRE(target.NextU64() == v);
    }

    // Reject wrong sizes and all-zero payloads without mutating existing state
    const Xoshiro256PlusPlus::State preserved = target.GetState();
    CHECK_FALSE(target.DeserializeState(ByteSpan{}));
    CHECK_FALSE(target.DeserializeState(ByteSpan{wire.data(), 16u}));
    CHECK_FALSE(target.DeserializeState(ByteSpan{wire.data(), 31u}));
    std::array<byte, 33> too_long{};
    CHECK_FALSE(target.DeserializeState(ByteSpan{too_long}));
    std::array<byte, 32> all_zero{};
    CHECK_FALSE(target.DeserializeState(ByteSpan{all_zero}));
    CHECK_FALSE(Xoshiro256PlusPlus::FromBytes(ByteSpan{all_zero}).has_value());
    CHECK(target.GetState() == preserved);
}

TEST_CASE("rng: test_splitmix64_seed_decorrelation") {
    // Adjacent seeds 0..255 must yield distinct 256-bit states and distinct initial outputs
    std::vector<Xoshiro256PlusPlus::State> states;
    std::vector<u64> first_outputs;
    states.reserve(256);
    first_outputs.reserve(256);
    for (u64 seed = 0; seed < 256; ++seed) {
        Xoshiro256PlusPlus rng{seed};
        states.push_back(rng.GetState());
        first_outputs.push_back(rng.NextU64());
    }
    for (usize i = 0; i < states.size(); ++i) {
        for (usize j = i + 1; j < states.size(); ++j) {
            REQUIRE_MESSAGE(states[i] != states[j], "SplitMix64 adjacent seeds collided in state");
            REQUIRE_MESSAGE(first_outputs[i] != first_outputs[j], "SplitMix64 adjacent seeds collided in output");
        }
    }

    // Single-bit seed flips must avalanche ~50% of all 256 state bits and ~50% of 64 output bits
    constexpr u64 kBaseSeed = 0x0123456789ABCDEFULL;
    Xoshiro256PlusPlus base_rng{kBaseSeed};
    const Xoshiro256PlusPlus::State base_state = base_rng.GetState();
    const u64 base_out = base_rng.NextU64();

    usize total_state_hamming = 0;
    usize total_out_hamming = 0;
    for (u32 bit = 0; bit < 64u; ++bit) {
        Xoshiro256PlusPlus flipped{kBaseSeed ^ (u64{1} << bit)};
        const Xoshiro256PlusPlus::State st = flipped.GetState();
        const u64 out = flipped.NextU64();

        usize state_diff = 0;
        for (usize lane = 0; lane < 4; ++lane) {
            state_diff += static_cast<usize>(std::popcount(base_state[lane] ^ st[lane]));
        }
        CHECK(state_diff >= 64u);
        total_state_hamming += state_diff;
        total_out_hamming += static_cast<usize>(std::popcount(base_out ^ out));
    }

    const f64 mean_state_hamming = static_cast<f64>(total_state_hamming) / 64.0;
    const f64 mean_out_hamming = static_cast<f64>(total_out_hamming) / 64.0;
    CHECK(mean_state_hamming > 108.0);
    CHECK(mean_state_hamming < 148.0);
    CHECK(mean_out_hamming > 26.0);
    CHECK(mean_out_hamming < 38.0);
}

TEST_CASE("rng: test_xoshiro256pp_jump_and_split_stream_independence") {
    // 1. Determinism and exact F2-linear commutation: jump(step^k(s)) == step^k(jump(s))
    Xoshiro256PlusPlus a{42ULL};
    Xoshiro256PlusPlus b{42ULL};
    a.Jump();
    for (int i = 0; i < 37; ++i) {
        (void)a.NextU64();
        (void)b.NextU64();
    }
    b.Jump();
    REQUIRE_MESSAGE(a.GetState() == b.GetState(), "jump() failed F2-linear commutation with next_u64()");

    Xoshiro256PlusPlus la{42ULL};
    Xoshiro256PlusPlus lb{42ULL};
    la.LongJump();
    for (int i = 0; i < 37; ++i) {
        (void)la.NextU64();
        (void)lb.NextU64();
    }
    lb.LongJump();
    REQUIRE_MESSAGE(la.GetState() == lb.GetState(), "long_jump() failed F2-linear commutation with next_u64()");

    // 2. split_stream(domain_id) is pure (does not mutate parent), deterministic, and domain-separated
    const Xoshiro256PlusPlus parent{0x51A7'2026ULL};
    const Xoshiro256PlusPlus::State parent_before = parent.GetState();
    Xoshiro256PlusPlus s_dom0_a = parent.SplitStream(u64{0});
    Xoshiro256PlusPlus s_dom0_b = parent.SplitStream(u64{0});
    Xoshiro256PlusPlus s_dom1 = parent.SplitStream(u64{1});
    Xoshiro256PlusPlus s_dom2 = parent.SplitStream(u64{2});
    Xoshiro256PlusPlus s_named = parent.SplitStream("loot_table"_id);
    CHECK(parent.GetState() == parent_before);
    CHECK(s_dom0_a.GetState() == s_dom0_b.GetState());
    CHECK(s_dom0_a.GetState() != parent.GetState());
    CHECK(s_dom0_a.GetState() != s_dom1.GetState());
    CHECK(s_dom1.GetState() != s_dom2.GetState());
    CHECK(s_dom0_a.GetState() != s_named.GetState());
}

TEST_CASE("rng: test_rng_hub_isolation") {
    RNGHub hub1{77777ULL};
    RNGHub hub2{77777ULL};

    // Advance fx_cosmetic heavily on hub1 only; battle & drops must remain 100% unaffected!
    for (int i = 0; i < 500; ++i) {
        (void)hub1.FxCosmetic().NextU64();
    }

    for (int i = 0; i < 32; ++i) {
        REQUIRE_MESSAGE(hub1.Battle().NextU64() == hub2.Battle().NextU64(), "battle stream affected by fx_cosmetic");
        REQUIRE_MESSAGE(hub1.Encounter().NextU64() == hub2.Encounter().NextU64(), "encounter stream mismatch");
        REQUIRE_MESSAGE(hub1.Drops().NextU64() == hub2.Drops().NextU64(), "drops stream mismatch");
        REQUIRE_MESSAGE(hub1.Ai().NextU64() == hub2.Ai().NextU64(), "ai stream mismatch");
        REQUIRE_MESSAGE(hub1.Minigame().NextU64() == hub2.Minigame().NextU64(), "minigame stream mismatch");
    }

    // Distinct streams must not share identical sequences.
    RNGHub hub3{77777ULL};
    REQUIRE_MESSAGE(hub3.Battle().NextU64() != hub3.Drops().NextU64(), "battle and drops streams collided");

    // Arbitrary custom StrID streams are deterministic and isolated.
    const u64 custom1 = hub1.Stream("weather_table"_id).NextU64();
    const u64 custom2 = hub2.Stream("weather_table"_id).NextU64();
    REQUIRE_MESSAGE(custom1 == custom2, "custom StrID stream not deterministic");

    // Domain-separated split_stream() from RNGHub is deterministic and isolated.
    Xoshiro256PlusPlus split1 = hub1.SplitStream("procedural_dungeon"_id);
    Xoshiro256PlusPlus split2 = hub2.SplitStream("procedural_dungeon"_id);
    Xoshiro256PlusPlus split3 = hub1.SplitStream(u64{42});
    CHECK(split1.NextU64() == split2.NextU64());
    CHECK(split1.GetState() != split3.GetState());

    // Reseed restores initial sequences.
    hub1.Reseed(77777ULL);
    RNGHub fresh{77777ULL};
    REQUIRE_MESSAGE(hub1.Battle().NextU64() == fresh.Battle().NextU64(), "RNGHub reseed failed");

    // Canonical deterministic serialize_streams / deserialize_streams round-trip (independent of creation order).
    RNGHub ordered_a{998877ULL};
    (void)ordered_a.Stream("alpha"_id).NextU64();
    (void)ordered_a.Stream("beta"_id).NextU64();
    RNGHub ordered_b{998877ULL};
    (void)ordered_b.Stream("beta"_id).NextU64();
    (void)ordered_b.Stream("alpha"_id).NextU64();
    const auto bytes_a = ordered_a.SerializeStreams();
    const auto bytes_b = ordered_b.SerializeStreams();
    REQUIRE(bytes_a == bytes_b);
    RNGHub restored{123ULL};
    REQUIRE(restored.DeserializeStreams(998877ULL, bytes_a));
    CHECK(restored.MasterSeed() == 998877ULL);
    CHECK(restored.Stream("alpha"_id).NextU64() == ordered_a.Stream("alpha"_id).NextU64());
    CHECK(restored.Stream("beta"_id).NextU64() == ordered_a.Stream("beta"_id).NextU64());
}

} // namespace

} // namespace rng_section

namespace crash_report_test_section {
namespace {
namespace fs = std::filesystem;

using namespace core;

std::expected<std::shared_ptr<const io::Mount>, io::VfsError> MountZipFromDisk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    std::vector<byte> bytes;
    in.seekg(0, std::ios::end);
    const auto sz = in.tellg();
    in.seekg(0, std::ios::beg);
    if (sz > 0) {
        bytes.resize(static_cast<usize>(sz));
        in.read(reinterpret_cast<char*>(bytes.data()), sz);
    }
    return io::MakeZipMount(std::make_shared<io::MemorySource>(std::move(bytes)));
}

Str ReadZipEntry(const io::Vfs& vfs, StrView name) {
    auto src = vfs.Open(name);
    REQUIRE_MESSAGE(src.has_value(), "expected zip entry missing");
    Str out(static_cast<usize>((*src)->size()), '\0');
    if (!out.empty()) {
        const auto got = (*src)->ReadAt(0u, std::as_writable_bytes(std::span{out}));
        REQUIRE_MESSAGE((got.has_value() && *got == out.size()), "short zip entry read");
    }
    return out;
}

void AssertNoLeaks(StrView text, const char* where) {
    static constexpr std::array<StrView, 9> kForbidden{
        "alice", "bob", "charlie", "/home/", "/Users/", "C:\\Users\\", "slot0.sav", "assets.zip", "disc.bin",
    };
    for (const StrView token : kForbidden) {
        if (text.contains(token)) {
            throw std::runtime_error(Str("privacy/asset leak ('") + Str(token) + "') in " + where);
        }
    }
}

TEST_CASE("crash_report_test: test_sanitized_bundle_and_forbidden_attachments") {
    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path();

    CrashReportInput input;
    input.bundle_id = "20261214-234000-test";
    input.app_name = "OpenEngine";
    input.app_version = "0.1.0";
    input.platform = "linux-x86_64";
    input.repo_slug = "example/openengine";
    input.summary_title = "Crash in /home/alice/secret/save.sav";
    input.reason = R"(Fatal fault under /Users/bob/Desktop/file and C:\Users\charlie\AppData\Local\cfg)";
    input.raw_log = "[info] user=alice path=/home/alice/secret/save.sav\n"
                    "[warn] mac=/Users/bob/Desktop/file win=C:\\Users\\charlie\\AppData\\data\n";
    input.stack_summary = "#0 0x1000 in /home/alice/build/app";
    input.labels = {"bug", "crash"};
    input.sensitive_tokens = {"alice", "bob", "charlie"};
    input.extra_attachments = {
        {"slot0.sav", "SHOULD_NOT_BE_INCLUDED"},
        {"assets.zip", "SHOULD_NOT_BE_INCLUDED"},
        {"disc.bin", "SHOULD_NOT_BE_INCLUDED"},
        {"config_summary.toml", "renderer = \"null\"\npath = \"/home/alice/work\"\n"},
    };

    const auto built = CreateCrashBundle(tmp.string(), input, 5u);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().c_str()));
    REQUIRE_MESSAGE(built->omitted_attachments == 3u, "expected 3 forbidden attachments omitted");
    REQUIRE_MESSAGE((fs::exists(built->share_zip_path) && fs::exists(built->issue_md_path)),
                    "bundle output files missing");
    REQUIRE_MESSAGE(built->github_issue_url.starts_with("https://github.com/example/openengine/issues/new?"),
                    "GitHub issue URL prefix invalid");
    REQUIRE_MESSAGE(built->github_issue_url.size() <= 6000u, "GitHub issue URL exceeded max length");

    AssertNoLeaks(built->issue_markdown, "issue_markdown");
    AssertNoLeaks(built->github_issue_url, "github_issue_url");

    auto zip = MountZipFromDisk(built->share_zip_path);
    REQUIRE_MESSAGE(zip.has_value(), "failed to mount share.zip via io::MakeZipMount");
    io::Vfs vfs;
    vfs.Add(*zip);
    const auto entries = vfs.List("");
    REQUIRE_MESSAGE((entries.has_value() && entries->size() == 4u), "expected exactly 4 safe entries in share.zip");

    const Str issue_md = ReadZipEntry(vfs, "ISSUE.md");
    const Str meta_toml = ReadZipEntry(vfs, "crash_meta.toml");
    const Str log_txt = ReadZipEntry(vfs, "sanitized.log");
    const Str cfg_toml = ReadZipEntry(vfs, "config_summary.toml");

    REQUIRE_MESSAGE((!issue_md.empty() && !meta_toml.empty() && !log_txt.empty() && !cfg_toml.empty()),
                    "one or more share.zip entries empty");
    AssertNoLeaks(issue_md, "zip:ISSUE.md");
    AssertNoLeaks(meta_toml, "zip:crash_meta.toml");
    AssertNoLeaks(log_txt, "zip:sanitized.log");
    AssertNoLeaks(cfg_toml, "zip:config_summary.toml");
}

TEST_CASE("crash_report_test: test_last_5_retention_and_unrelated_file") {

    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path();

    {
        std::ofstream keep(tmp / "keep_me.txt", std::ios::binary);
        keep << "do not touch";
    }

    for (int i = 1; i <= 8; ++i) {
        CrashReportInput in;
        in.bundle_id = "20261214-23000" + std::to_string(i);
        in.summary_title = "Crash #" + std::to_string(i);
        in.reason = "synthetic test";
        in.raw_log = "log line";
        const auto res = CreateCrashBundle(tmp.string(), in, 5u);
        REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().c_str()));
    }

    // Oldest 3 (1, 2, 3) must be pruned; newest 5 (4..8) + keep_me.txt must remain!
    for (int i = 1; i <= 3; ++i) {
        const Str id = "20261214-23000" + std::to_string(i);
        REQUIRE_MESSAGE(!fs::exists(tmp / (id + ".share.zip")), "old .share.zip was not pruned");
        REQUIRE_MESSAGE(!fs::exists(tmp / (id + ".ISSUE.md")), "old .ISSUE.md was not pruned");
    }
    for (int i = 4; i <= 8; ++i) {
        const Str id = "20261214-23000" + std::to_string(i);
        REQUIRE_MESSAGE(fs::exists(tmp / (id + ".share.zip")), "recent .share.zip missing");
        REQUIRE_MESSAGE(fs::exists(tmp / (id + ".ISSUE.md")), "recent .ISSUE.md missing");
    }
    REQUIRE_MESSAGE(fs::exists(tmp / "keep_me.txt"), "unrelated file was removed by retention");
}

TEST_CASE("crash_report: rejects_traversal_bundle_id_and_scrubs_space_usernames") {
    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path();

    // Path-traversal and slash bundle_ids MUST be rejected
    CrashReportInput bad1;
    bad1.bundle_id = "../escape";
    CHECK(!CreateCrashBundle(tmp.string(), bad1, 5u).has_value());

    CrashReportInput bad2;
    bad2.bundle_id = "sub/dir";
    CHECK(!CreateCrashBundle(tmp.string(), bad2, 5u).has_value());

    CrashReportInput bad3;
    bad3.bundle_id = "bad\\slash";
    CHECK(!CreateCrashBundle(tmp.string(), bad3, 5u).has_value());

    // Space-containing usernames must be fully scrubbed up to next path separator
    CrashReportInput space_in;
    space_in.bundle_id = "20261215-001500-spaces";
    space_in.summary_title = "Crash under /home/John Doe/save.sav";
    space_in.reason = R"(mac=/Users/Jane Smith/cfg win=C:\Users\John Doe\AppData\file)";
    space_in.raw_log = "/home/John Doe/work/log.txt\n/Users/Jane Smith/Library/a\nC:\\Users\\John Doe\\AppData\\b\n";
    const auto res = CreateCrashBundle(tmp.string(), space_in, 5u);
    REQUIRE(res.has_value());
    CHECK(!res->issue_markdown.contains("John Doe"));
    CHECK(!res->issue_markdown.contains("Jane Smith"));
    CHECK(!res->github_issue_url.contains("John"));
    CHECK(!res->github_issue_url.contains("Jane"));

    auto zip = MountZipFromDisk(res->share_zip_path);
    REQUIRE(zip.has_value());
    io::Vfs vfs;
    vfs.Add(*zip);
    const Str log_txt = ReadZipEntry(vfs, "sanitized.log");
    CHECK(!log_txt.contains("John Doe"));
    CHECK(!log_txt.contains("Jane Smith"));
    CHECK(log_txt.contains("<HOME>/work/log.txt"));
}
} // namespace

} // namespace crash_report_test_section

namespace perf_primitives_test_section {
namespace {

using namespace core;
using namespace core::literals;

// Valid 1x1 RGBA PNG (67 bytes).
constexpr u8 kValidPng1x1[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

TEST_CASE("perf_primitives: RuntimePerfConfig clamps non-vanilla toggles in deterministic/vanilla modes") {
    auto cfg = RuntimePerfConfig::Fluid(240u);
    CHECK(cfg.high_hz_interpolation);
    CHECK(cfg.late_latch_input);
    CHECK(cfg.async_save_compression);
    CHECK(cfg.predictive_prefetch);
    CHECK(cfg.mod_live_reload);
    CHECK(cfg.present_hz == 240u);

    cfg.deterministic_mode = true;
    const auto det = cfg.Effective();
    CHECK_FALSE(det.high_hz_interpolation);
    CHECK_FALSE(det.late_latch_input);
    CHECK_FALSE(det.async_save_compression);
    CHECK_FALSE(det.predictive_prefetch);
    CHECK_FALSE(det.mod_live_reload);
    CHECK(det.present_hz == 60u);

    auto van = RuntimePerfConfig::Fluid(144u);
    van.vanilla_mode = true;
    const auto eff = van.Effective();
    CHECK_FALSE(eff.high_hz_interpolation);
    CHECK_FALSE(eff.late_latch_input);
    CHECK_FALSE(eff.async_save_compression);
    CHECK_FALSE(eff.predictive_prefetch);
    CHECK_FALSE(eff.mod_live_reload);
    CHECK(eff.present_hz == 60u);

    // Hardware-aware default cache sizing (RPi3 <= 2 GB tight budget vs Steam Deck / desktop generous budget).
    constexpr usize kMiB = usize{1024} * 1024u;
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(0u) == 16u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(1024u) == 4u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(2048u) == 4u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(4096u) == 16u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(8192u) == 32u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(16384u) == 64u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(32768u) == 64u * kMiB);

    const auto rpi3 = RuntimePerfConfig{}.WithSystemRamMb(1024u).Effective();
    CHECK(rpi3.lru_cache_budget_bytes == 4u * kMiB);
    CHECK(rpi3.texture_cache_budget_bytes == 4u * kMiB);

    const auto deck = RuntimePerfConfig::Fluid(90u).WithSystemRamMb(16384u).Effective();
    CHECK(deck.lru_cache_budget_bytes == 64u * kMiB);
    CHECK(deck.texture_cache_budget_bytes == 64u * kMiB);
}

TEST_CASE("perf_primitives: BoundedLRUCache enforces O(1) MRU and dual entry+byte budgets") {
    BoundedLRUCache<u32, u32> cache{4u, 300u};
    CHECK(cache.Put(1u, 10u, 100u));
    CHECK(cache.Put(2u, 20u, 100u));
    CHECK(cache.Put(3u, 30u, 100u));
    CHECK(cache.size() == 3u);
    CHECK(cache.BytesUsed() == 300u);

    // Touch key 1 so key 2 becomes LRU victim.
    REQUIRE(cache.find(1u) != nullptr);
    CHECK(*cache.find(1u) == 10u);

    // Inserting key 4 (100 bytes) must evict key 2 to stay <= 300 bytes.
    CHECK(cache.Put(4u, 40u, 100u));
    CHECK_FALSE(cache.contains(2u));
    CHECK(cache.contains(1u));
    CHECK(cache.contains(3u));
    CHECK(cache.contains(4u));
    CHECK(cache.BytesUsed() == 300u);

    // Oversized item (> max_bytes) is rejected without corrupting cache.
    CHECK_FALSE(cache.Put(99u, 990u, 500u));
    CHECK(cache.size() == 3u);

    const auto st = cache.Stats();
    CHECK(st.hits >= 2u);
    CHECK(st.evictions == 1u);
}

TEST_CASE("perf_primitives: BoundedLRUCache tombstone cleanup and overflow-safe byte accounting") {
    // Fixed-capacity churn must clean tombstones in place without unbounded hash table doubling.
    BoundedLRUCache<u32, u32> churn{16u, 0u};
    const usize initial_table_cap = churn.TableCapacity();
    for (u32 i = 0u; i < 20000u; ++i) {
        CHECK(churn.Put(i, i * 3u));
    }
    CHECK(churn.size() == 16u);
    CHECK(churn.TableCapacity() == initial_table_cap);
    for (u32 i = 20000u - 16u; i < 20000u; ++i) {
        REQUIRE(churn.find(i) != nullptr);
        CHECK(*churn.find(i) == i * 3u);
    }
    CHECK_FALSE(churn.contains(0u));

    // Overflow-safe m_bytes_used + byte_cost on insertion when near usize::max().
    constexpr usize kMaxUsize = std::numeric_limits<usize>::max();
    BoundedLRUCache<u32, u32> bounded{4u, kMaxUsize};
    CHECK(bounded.Put(1u, 10u, kMaxUsize - 100u));
    CHECK(bounded.Put(2u, 20u, 200u));
    CHECK_FALSE(bounded.contains(1u));
    CHECK(bounded.contains(2u));
    CHECK(bounded.BytesUsed() == 200u);

    // Overflow-safe m_bytes_used + byte_cost on replacement when existing + new cost would wrap usize.
    bounded.clear();
    CHECK(bounded.Put(1u, 10u, kMaxUsize - 100u));
    CHECK(bounded.Put(2u, 20u, 50u));
    CHECK(bounded.BytesUsed() == kMaxUsize - 50u);
    CHECK(bounded.Put(2u, 25u, 200u));
    CHECK_FALSE(bounded.contains(1u));
    REQUIRE(bounded.find(2u) != nullptr);
    CHECK(*bounded.find(2u) == 25u);
    CHECK(bounded.BytesUsed() == 200u);

    // Overflow-safe accounting even with unbounded max_bytes == 0.
    BoundedLRUCache<u32, u32> unbounded{4u, 0u};
    CHECK(unbounded.Put(1u, 10u, kMaxUsize - 10u));
    CHECK(unbounded.Put(2u, 20u, 100u));
    CHECK_FALSE(unbounded.contains(1u));
    CHECK(unbounded.BytesUsed() == 100u);
}

TEST_CASE("perf_primitives: AsyncTextureDecoder decodes off-thread with Wuffs/stb and invalidates cleanly") {
    JobSystem jobs{2u};
    AsyncTextureDecoder decoder{jobs, 16u, usize{1024} * 1024};

    std::vector<byte> png(sizeof(kValidPng1x1));
    std::memcpy(png.data(), kValidPng1x1, sizeof(kValidPng1x1));

    CHECK(decoder.PrefetchPng("mod.tex.hero"_id, png));
    // Duplicate in-flight or cached request deduplicates.
    auto img = decoder.WaitFor("mod.tex.hero"_id);
    REQUIRE(img != nullptr);
    CHECK(img->width == 1u);
    CHECK(img->height == 1u);
    CHECK(img->rgba8.size() == 4u);

    CHECK_FALSE(decoder.PrefetchPng("mod.tex.hero"_id, png));
    CHECK(decoder.TryGet("mod.tex.hero"_id) != nullptr);

    // Live-reload invalidation removes cached texture so next prefetch re-decodes.
    CHECK(decoder.Invalidate("mod.tex.hero"_id));
    CHECK(decoder.TryGet("mod.tex.hero"_id) == nullptr);
    CHECK(decoder.Stats().completed_decodes == 1u);
}

TEST_CASE("perf_primitives: CpuFeatures and UnpackRgb24ToRgba8 runtime SIMD match scalar across all tail lengths") {
    const CpuCapabilities& caps = CpuFeatures();
    CHECK(caps.logical_cores >= 1u);
    CHECK(!CpuSimdLevelName(caps.simd_level).empty());
    CHECK(PixelSimdTargetName() != nullptr);

    for (usize count = 0u; count <= 67u; ++count) {
        std::vector<u8> src(count * 3u);
        for (usize i = 0u; i < src.size(); ++i) src[i] = static_cast<u8>((i * 37u + 13u) & 0xFFu);
        std::vector<u8> dst(count * 4u, 0u);
        UnpackRgb24ToRgba8(src.data(), dst.data(), count);
        for (usize p = 0u; p < count; ++p) {
            CHECK(dst[p * 4u + 0u] == src[p * 3u + 0u]);
            CHECK(dst[p * 4u + 1u] == src[p * 3u + 1u]);
            CHECK(dst[p * 4u + 2u] == src[p * 3u + 2u]);
            CHECK(dst[p * 4u + 3u] == 0xFFu);
        }
    }

    constexpr usize kFramePixels = 320u * 240u;
    std::vector<u8> frame_src(kFramePixels * 3u, 0x5Au);
    std::vector<u8> frame_dst(kFramePixels * 4u, 0u);
    UnpackRgb24ToRgba8(frame_src.data(), frame_dst.data(), kFramePixels);
    CHECK(frame_dst[0] == 0x5Au);
    CHECK(frame_dst[3] == 0xFFu);
    CHECK(frame_dst.back() == 0xFFu);
}

TEST_CASE("perf_primitives: UnpackRgb555ToRgba8 and ExpandClut8ToRgba8 match scalar 0-LSB across tail lengths") {
    auto expected_ch = [](u16 v5) -> u8 { return static_cast<u8>((static_cast<u32>(v5) * 255u) / 31u); };

    for (bool zero_transparent : {false, true}) {
        for (usize count = 0u; count <= 67u; ++count) {
            std::vector<u16> src(count);
            for (usize i = 0u; i < count; ++i) {
                src[i] = (i % 9u == 0u) ? u16{0u} : static_cast<u16>((i * 211u + 17u) & 0xFFFFu);
            }
            std::vector<u8> dst(count * 4u, 0xCCu);
            UnpackRgb555ToRgba8(src.data(), dst.data(), count, zero_transparent);
            for (usize p = 0u; p < count; ++p) {
                const u16 w = src[p];
                if (zero_transparent && w == 0u) {
                    CHECK(dst[p * 4u + 0u] == 0u);
                    CHECK(dst[p * 4u + 1u] == 0u);
                    CHECK(dst[p * 4u + 2u] == 0u);
                    CHECK(dst[p * 4u + 3u] == 0u);
                } else {
                    CHECK(dst[p * 4u + 0u] == expected_ch(static_cast<u16>(w & 31u)));
                    CHECK(dst[p * 4u + 1u] == expected_ch(static_cast<u16>((w >> 5u) & 31u)));
                    CHECK(dst[p * 4u + 2u] == expected_ch(static_cast<u16>((w >> 10u) & 31u)));
                    CHECK(dst[p * 4u + 3u] == 0xFFu);
                }
            }
        }
    }

    std::vector<u32> palette(256u);
    for (usize i = 0u; i < 256u; ++i) {
        palette[i] = (static_cast<u32>((i * 3u) & 0xFFu)) | (static_cast<u32>((i * 5u) & 0xFFu) << 8u) |
                     (static_cast<u32>((i * 7u) & 0xFFu) << 16u) | (static_cast<u32>((i == 0u ? 0u : 255u)) << 24u);
    }
    for (usize count = 0u; count <= 67u; ++count) {
        std::vector<u8> idx(count);
        for (usize i = 0u; i < count; ++i) idx[i] = static_cast<u8>((i * 29u + 3u) & 0xFFu);
        std::vector<u8> dst(count * 4u, 0u);
        ExpandClut8ToRgba8(idx.data(), palette.data(), dst.data(), count);
        for (usize p = 0u; p < count; ++p) {
            u32 got = 0u;
            std::memcpy(&got, dst.data() + p * 4u, sizeof(u32));
            CHECK(got == palette[idx[p]]);
        }
    }
}

TEST_CASE("perf_primitives: core::math batch SIMD kernels match scalar across tail lengths") {
    CHECK(math::MathSimdTargetName() != nullptr);

    const Quat rot = math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::DegToRad(42.0f));
    const Mat4 xform = math::ComposeTrs(Vec3{3.0f, -2.0f, 5.0f}, rot, Vec3{1.5f, 0.75f, 2.0f});
    const Frustum frustum{{
        Plane{Vec3{1.0f, 0.0f, 0.0f}, 10.0f},
        Plane{Vec3{-1.0f, 0.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, 1.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, -1.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, 0.0f, -1.0f}, -0.1f},
        Plane{Vec3{0.0f, 0.0f, 1.0f}, 100.0f},
    }};

    for (usize count = 0u; count <= 67u; ++count) {
        std::vector<f32> a(count);
        std::vector<f32> b(count);
        std::vector<f32> out(count, 0.0f);
        std::vector<Vec3> pts_in(count);
        std::vector<Vec3> pts_out(count);
        std::vector<f32> cx(count);
        std::vector<f32> cy(count);
        std::vector<f32> cz(count);
        std::vector<f32> rad(count);
        std::vector<u8> vis(count, 255u);

        for (usize i = 0u; i < count; ++i) {
            const f32 fi = static_cast<f32>(i);
            a[i] = fi * 0.25f - 3.0f;
            b[i] = fi * -0.5f + 7.0f;
            pts_in[i] = Vec3{fi * 0.1f - 2.0f, fi * -0.2f + 1.0f, fi * 0.15f - 4.0f};
            cx[i] = (i % 3u == 0u) ? 0.0f : (fi - 30.0f);
            cy[i] = (i % 5u == 0u) ? 0.0f : (fi * 2.0f - 20.0f);
            cz[i] = (i % 2u == 0u) ? -10.0f : 15.0f;
            rad[i] = 1.25f;
        }

        const f32 t = 0.37f;
        math::LerpF32Batch(a.data(), b.data(), out.data(), count, t);
        math::TransformPointsMat4Batch(xform, pts_in.data(), pts_out.data(), count);
        math::CullSpheresFrustumBatch(frustum, cx.data(), cy.data(), cz.data(), rad.data(), vis.data(), count);

        for (usize i = 0u; i < count; ++i) {
            const f32 exp_lerp = a[i] + (b[i] - a[i]) * t;
            CHECK(out[i] == doctest::Approx(exp_lerp).epsilon(1e-5f));

            const Vec4 exp_pt = xform * Vec4{pts_in[i].x, pts_in[i].y, pts_in[i].z, 1.0f};
            CHECK(pts_out[i].x == doctest::Approx(exp_pt.x).epsilon(1e-4f));
            CHECK(pts_out[i].y == doctest::Approx(exp_pt.y).epsilon(1e-4f));
            CHECK(pts_out[i].z == doctest::Approx(exp_pt.z).epsilon(1e-4f));

            const u8 exp_vis = frustum.Intersects(Sphere{Vec3{cx[i], cy[i], cz[i]}, rad[i]}) ? u8{1u} : u8{0u};
            CHECK(vis[i] == exp_vis);
        }
    }
}

} // namespace

} // namespace perf_primitives_test_section
