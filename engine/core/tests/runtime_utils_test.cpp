#include <engine/core/clock.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <stdexcept>
#include <string>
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
