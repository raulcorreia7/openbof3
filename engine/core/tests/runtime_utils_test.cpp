#include <engine/core/achievements.hpp>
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
#include <engine/core/qa_attestation.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/save/state_slots.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/core/zip/mount.hpp>

#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

std::atomic<u32> g_log_count{0}, g_trace_begins{0}, g_trace_ends{0};
void TestLogSink(const LogRecord&, void*) {
    g_log_count.fetch_add(1, std::memory_order_relaxed);
}
void TestTraceBegin(cstr) {
    g_trace_begins.fetch_add(1, std::memory_order_relaxed);
}
void TestTraceEnd() {
    g_trace_ends.fetch_add(1, std::memory_order_relaxed);
}

Str ReadZipEntry(const io::Vfs& vfs, StrView name) {
    auto src = vfs.Open(name);
    REQUIRE(src);
    Str out(static_cast<usize>((*src)->size()), '\0');
    if (!out.empty()) REQUIRE((*src)->ReadAt(0u, std::as_writable_bytes(std::span{out})) == out.size());
    return out;
}

void AssertNoLeaks(StrView text) {
    for (const StrView tok : std::array<StrView, 9>{"alice", "bob", "charlie", "/home/", "/Users/", "C:\\Users\\",
                                                    "slot0.sav", "assets.zip", "disc.bin"}) {
        CHECK_FALSE(text.contains(tok));
    }
}

constexpr u8 kValidPng1x1[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

TEST_CASE("clock: FixedStepClock, FrameClock, and SleepPrecise") {
    FixedStepClock clock(9ms);
    FixedStepClock combined(9ms);
    u64 steps = 0u;
    for (const auto d : std::array{1ms, 17ms, 0ms, 2ms, 13ms}) steps += clock.Advance(d);
    CHECK((steps == 3u && steps == combined.Advance(33ms) && clock.Remainder() == 6ms &&
           clock.Remainder() == combined.Remainder() && clock.StepDuration() == 9ms &&
           clock.StepSeconds() == doctest::Approx(0.009)));

    constexpr auto kMax = std::chrono::nanoseconds::max();
    FixedStepClock big(kMax);
    CHECK((big.Advance(kMax - 1ns) == 0u && big.Advance(kMax - 1ns) == 1u && big.Remainder() == kMax - 2ns &&
           big.Advance(2ns) == 1u && big.Remainder() == 0ns));

    CHECK_THROWS_AS((void)FixedStepClock(0ns), std::invalid_argument);
    CHECK_THROWS_AS((void)FixedStepClock(-1ns), std::invalid_argument);
    FixedStepClock neg(3ns);
    CHECK(neg.Advance(2ns) == 0u);
    CHECK_THROWS_AS((void)neg.Advance(-1ns), std::invalid_argument);
    CHECK(neg.Remainder() == 2ns);

    const auto t0 = FrameClock::Clock::now();
    FrameClock fc(t0);
    CHECK(fc.MaxFrameDt() == doctest::Approx(0.25));
    CHECK((fc.Tick(t0 + 16ms) == doctest::Approx(0.016) && fc.FrameCount() == 1u));
    CHECK((fc.Tick(t0 + 2016ms) == doctest::Approx(0.25) && fc.LastDt() == doctest::Approx(0.25) &&
           fc.TotalSeconds() == doctest::Approx(0.266)));
    CHECK(fc.Tick(t0 + 1000ms) == doctest::Approx(0.0));
    fc.Reset(t0 + 5000ms);
    CHECK((fc.LastDt() == doctest::Approx(0.0) && fc.Tick(t0 + 5010ms) == doctest::Approx(0.010)));

    using Clock = std::chrono::steady_clock;
    const auto t_nop = Clock::now();
    SleepPreciseNs(0);
    SleepPreciseNs(-1000);
    SleepPreciseUntil(t_nop - 1ms);
    CHECK((Clock::now() - t_nop) < 50ms);
    const auto t_sl = Clock::now();
    SleepPreciseNs(1'500'000);
    const auto el = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t_sl).count();
    CHECK((el >= 1'000'000 && el < 250'000'000));
    const auto target = Clock::now() + 2ms;
    SleepPreciseUntil(target);
    CHECK(Clock::now() >= target);
}

TEST_CASE("jobs: parallel_for, pinned, nested wait, scratch/interner stress, log/trace, u32 range, foreign TLS") {
    JobSystem jobs{4};
    REQUIRE((jobs.WorkerCount() == 4u && jobs.TotalThreads() == 5u));
    std::vector<u32> out(4096u, 0u);
    jobs.ParallelFor(4096u, 32u, [&](u32 s, u32 e, u32) {
        for (u32 i = s; i < e; ++i) out[i] = i * 2u + 1u;
    });
    for (u32 i = 0u; i < 4096u; ++i) CHECK(out[i] == i * 2u + 1u);

    struct WorkerPinned final : PinnedTask {
        std::atomic<u32> ran_on{999u};
        explicit WorkerPinned(u32 t) : PinnedTask(t) {}
        void Execute() override { ran_on.store(thread_num, std::memory_order_release); }
    } wp{1u};
    jobs.AddPinnedTask(&wp);
    jobs.WaitForPinnedTask(&wp);
    CHECK((wp.IsComplete() && wp.ran_on.load() == 1u));

    struct MainPinned final : PinnedTask {
        bool ran = false;
        MainPinned() : PinnedTask(0u) {}
        void Execute() override { ran = true; }
    } mp{};
    jobs.AddPinnedTask(&mp);
    jobs.RunPinnedTasks();
    CHECK((mp.IsComplete() && mp.ran));

    // Nested WaitForTask with 1 worker cannot deadlock.
    {
        JobSystem single{1};
        std::vector<u64> sums(16u, 0u);
        single.ParallelFor(16u, 1u, [&](u32 os, u32 oe, u32) {
            for (u32 o = os; o < oe; ++o) {
                std::atomic<u64> part{0u};
                single.ParallelFor(64u, 8u, [&](u32 is, u32 ie, u32) {
                    u64 loc = 0u;
                    for (u32 i = is; i < ie; ++i) loc += u64{o + 1u} * u64{i + 1u};
                    part.fetch_add(loc, std::memory_order_relaxed);
                });
                sums[o] = part.load(std::memory_order_acquire);
            }
        });
        for (u32 o = 0u; o < 16u; ++o) CHECK(sums[o] == u64{o + 1u} * (64u * 65u / 2u));
    }

    // Concurrent scratch + interner stress.
    StringInterner interner{usize{8} * 1024 * 1024};
    std::atomic<bool> failed{false};
    jobs.ParallelFor(512u, 4u, [&](u32 s, u32 e, u32) {
        for (u32 i = s; i < e; ++i) {
            ScratchGuard s1 = AcquireScratch();
            const std::array<const VirtualArena*, 1> conf{&s1.Arena()};
            ScratchGuard s2 = AcquireScratch(conf);
            const std::string key = "job_stress_key_" + std::to_string(i % 64u);
            if (&s1.Arena() == &s2.Arena() ||
                interner.Resolve(interner.Intern(s1.Arena().DupString(key).View())).View() != key) {
                failed.store(true, std::memory_order_relaxed);
                return;
            }
        }
    });
    CHECK((!failed.load() && interner.Count() == 64u));

    // Log & trace macros.
    g_log_count.store(0u);
    g_trace_begins.store(0u);
    g_trace_ends.store(0u);
    SetStructuredLogSink(&TestLogSink, nullptr);
    SetLogLevel(LogLevel::Warn);
    ENGINE_LOG_INFO("jobs", "filtered_out");
    ENGINE_LOG_WARN("jobs", "emitted_warn");
    ENGINE_LOG_ERROR("jobs", "emitted_error");
    SetStructuredLogSink(nullptr, nullptr);
    SetLogLevel(LogLevel::Info);
    SetTraceHooks(&TestTraceBegin, &TestTraceEnd);
    {
        ENGINE_TRACE_ZONE("outer");
        {
            ENGINE_TRACE_ZONE("inner");
        }
    }
    SetTraceHooks(nullptr, nullptr);
    CHECK((g_log_count.load() == 2u && g_trace_begins.load() == 2u && g_trace_ends.load() == 2u));

    // Large u32 range no-wrap + foreign TLS safety.
    constexpr u32 kMaxU32 = std::numeric_limits<u32>::max();
    struct RangeSumTask final : TaskSet {
        u32 max_t;
        std::atomic<u64> covered{0u};
        std::atomic<bool> invalid{false};
        RangeSumTask(u32 n, u32 mc, u32 t) noexcept : TaskSet(n, mc), max_t(t) {}
        void ExecuteRange(u32 s, u32 e, u32 tid) override {
            if (s >= e || e > set_size || tid >= max_t) {
                invalid.store(true, std::memory_order_relaxed);
                return;
            }
            covered.fetch_add(u64{e} - u64{s}, std::memory_order_relaxed);
        }
    };
    for (const u32 min_chunk : {0x4000'0000u, kMaxU32}) {
        RangeSumTask t{kMaxU32, min_chunk, jobs.TotalThreads()};
        jobs.AddTaskSet(&t);
        jobs.WaitForTask(&t);
        CHECK((!t.invalid.load() && t.covered.load() == u64{kMaxU32}));
    }

    JobSystem outer{6};
    JobSystem inner{1};
    std::atomic<bool> foreign_bad{false};
    outer.ParallelFor(24u, 1u, [&](u32 s, u32 e, u32) {
        for (u32 i = s; i < e; ++i) {
            std::atomic<u32> sum{0u};
            inner.ParallelFor(16u, 4u, [&](u32 is, u32 ie, u32 tid) {
                if (tid >= inner.TotalThreads()) foreign_bad.store(true, std::memory_order_relaxed);
                sum.fetch_add(ie - is, std::memory_order_relaxed);
            });
            struct InnerPinned final : PinnedTask {
                std::atomic<bool> ran{false};
                InnerPinned() : PinnedTask(1u) {}
                void Execute() override { ran.store(true, std::memory_order_release); }
            } p{};
            inner.AddPinnedTask(&p);
            inner.WaitForPinnedTask(&p);
            if (sum.load() != 16u || !p.ran.load(std::memory_order_acquire))
                foreign_bad.store(true, std::memory_order_relaxed);
        }
    });
    CHECK_FALSE(foreign_bad.load());
}

TEST_CASE("rng: Xoshiro256PlusPlus determinism, serialization, SplitMix64 avalanche, jump/split, and RNGHub") {
    Xoshiro256PlusPlus a{123456789ULL};
    Xoshiro256PlusPlus b{123456789ULL};
    for (int i = 0; i < 100; ++i) CHECK(a.NextU64() == b.NextU64());
    for (int i = 0; i < 100; ++i) {
        const f64 d = a.NextF64();
        const f32 f = a.NextF32();
        const u64 r = a.Range(10u, 20u);
        CHECK((d >= 0.0 && d < 1.0 && f >= 0.0f && f < 1.0f && r >= 10u && r <= 20u));
    }
    CHECK((a.Range(7u, 7u) == 7u && a.Range(12u, 4u) == 12u));
    (void)a.Range(0u, std::numeric_limits<u64>::max());
    Xoshiro256PlusPlus z{Xoshiro256PlusPlus::State{0, 0, 0, 0}};
    CHECK((z.GetState() != Xoshiro256PlusPlus::State{0, 0, 0, 0} && z.NextU64() != 0u));
    z.SetState({0, 0, 0, 0});
    CHECK((z.GetState() != Xoshiro256PlusPlus::State{0, 0, 0, 0} && z.NextU64() != 0u));

    // Serialization & invalid payload rejection.
    Xoshiro256PlusPlus orig{0xCAFEBABE12345678ULL};
    for (int i = 0; i < 17; ++i) (void)orig.NextU64();
    const auto raw_st = orig.GetState();
    const auto wire = orig.SerializeState();
    static_assert(Xoshiro256PlusPlus::kStateBytes == 32u);
    for (usize i = 0u; i < 8u; ++i) CHECK(static_cast<u8>(wire[i]) == static_cast<u8>((raw_st[0] >> (i * 8u)) & 0xFFu));
    std::array<u64, 64> exp{};
    for (u64& v : exp) v = orig.NextU64();
    auto restored = Xoshiro256PlusPlus::FromBytes(wire);
    REQUIRE((restored && restored->GetState() == raw_st));
    Xoshiro256PlusPlus target{999ULL};
    REQUIRE(target.DeserializeState(wire));
    for (u64 v : exp) CHECK((restored->NextU64() == v && target.NextU64() == v));
    const auto preserved = target.GetState();
    std::array<byte, 33> too_long{};
    std::array<byte, 32> all_zero{};
    for (const ByteSpan bad :
         {ByteSpan{}, ByteSpan{wire.data(), 16u}, ByteSpan{wire.data(), 31u}, ByteSpan{too_long}, ByteSpan{all_zero}})
        CHECK_FALSE(target.DeserializeState(bad));
    CHECK((!Xoshiro256PlusPlus::FromBytes(all_zero) && target.GetState() == preserved));

    // SplitMix64 decorrelation & avalanche.
    std::vector<Xoshiro256PlusPlus::State> sts;
    std::vector<u64> outs;
    for (u64 s = 0u; s < 256u; ++s) {
        Xoshiro256PlusPlus r{s};
        sts.push_back(r.GetState());
        outs.push_back(r.NextU64());
    }
    for (usize i = 0u; i < sts.size(); ++i)
        for (usize j = i + 1u; j < sts.size(); ++j) CHECK((sts[i] != sts[j] && outs[i] != outs[j]));
    constexpr u64 kBase = 0x0123456789ABCDEFULL;
    Xoshiro256PlusPlus br{kBase};
    const auto bs = br.GetState();
    const u64 bo = br.NextU64();
    usize tot_st = 0u;
    usize tot_out = 0u;
    for (u32 bit = 0u; bit < 64u; ++bit) {
        Xoshiro256PlusPlus fl{kBase ^ (u64{1} << bit)};
        const auto fs_st = fl.GetState();
        usize sd = 0u;
        for (usize l = 0u; l < 4u; ++l) sd += static_cast<usize>(std::popcount(bs[l] ^ fs_st[l]));
        CHECK(sd >= 64u);
        tot_st += sd;
        tot_out += static_cast<usize>(std::popcount(bo ^ fl.NextU64()));
    }
    CHECK((static_cast<f64>(tot_st) / 64.0 > 108.0 && static_cast<f64>(tot_st) / 64.0 < 148.0 &&
           static_cast<f64>(tot_out) / 64.0 > 26.0 && static_cast<f64>(tot_out) / 64.0 < 38.0));

    // Jump / LongJump commutation & SplitStream purity.
    Xoshiro256PlusPlus ja{42ULL};
    Xoshiro256PlusPlus jb{42ULL};
    Xoshiro256PlusPlus la{42ULL};
    Xoshiro256PlusPlus lb{42ULL};
    ja.Jump();
    la.LongJump();
    for (int i = 0; i < 37; ++i) {
        (void)ja.NextU64();
        (void)jb.NextU64();
        (void)la.NextU64();
        (void)lb.NextU64();
    }
    jb.Jump();
    lb.LongJump();
    CHECK((ja.GetState() == jb.GetState() && la.GetState() == lb.GetState()));
    const Xoshiro256PlusPlus par{0x51A7'2026ULL};
    const auto pb = par.GetState();
    CHECK((par.SplitStream(0u).GetState() == par.SplitStream(0u).GetState() && par.GetState() == pb &&
           par.SplitStream(0u).GetState() != pb && par.SplitStream(0u).GetState() != par.SplitStream(1u).GetState() &&
           par.SplitStream(1u).GetState() != par.SplitStream(2u).GetState() &&
           par.SplitStream(0u).GetState() != par.SplitStream("loot_table"_id).GetState()));

    // RNGHub isolation, reseed, canonical serialization.
    RNGHub h1{77777ULL};
    RNGHub h2{77777ULL};
    for (int i = 0; i < 500; ++i) (void)h1.FxCosmetic().NextU64();
    for (int i = 0; i < 32; ++i) {
        CHECK((h1.Battle().NextU64() == h2.Battle().NextU64() && h1.Encounter().NextU64() == h2.Encounter().NextU64() &&
               h1.Drops().NextU64() == h2.Drops().NextU64() && h1.Ai().NextU64() == h2.Ai().NextU64() &&
               h1.Minigame().NextU64() == h2.Minigame().NextU64()));
    }
    CHECK((RNGHub{77777ULL}.Battle().NextU64() != RNGHub{77777ULL}.Drops().NextU64() &&
           h1.Stream("weather_table"_id).NextU64() == h2.Stream("weather_table"_id).NextU64()));
    CHECK((h1.SplitStream("procedural_dungeon"_id).NextU64() == h2.SplitStream("procedural_dungeon"_id).NextU64() &&
           h1.SplitStream("procedural_dungeon"_id).GetState() != h1.SplitStream(42u).GetState()));
    h1.Reseed(77777ULL);
    CHECK(h1.Battle().NextU64() == RNGHub{77777ULL}.Battle().NextU64());

    RNGHub oa{998877ULL};
    RNGHub ob{998877ULL};
    RNGHub rest{123ULL};
    (void)oa.Stream("alpha"_id).NextU64();
    (void)oa.Stream("beta"_id).NextU64();
    (void)ob.Stream("beta"_id).NextU64();
    (void)ob.Stream("alpha"_id).NextU64();
    const auto ba = oa.SerializeStreams();
    REQUIRE((ba == ob.SerializeStreams() && rest.DeserializeStreams(998877ULL, ba)));
    CHECK((rest.MasterSeed() == 998877ULL && rest.Stream("alpha"_id).NextU64() == oa.Stream("alpha"_id).NextU64() &&
           rest.Stream("beta"_id).NextU64() == oa.Stream("beta"_id).NextU64()));
}

TEST_CASE("crash_report: sanitization, forbidden attachments, retention, traversal, and space usernames") {
    const fixtures::TemporaryDirectory tmp_dir;
    const auto tmp = tmp_dir.Path();

    CrashReportInput in{
        .bundle_id = "20261214-234000-test",
        .app_name = "OpenEngine",
        .app_version = "0.1.0",
        .platform = "linux-x86_64",
        .repo_slug = "example/openengine",
        .summary_title = "Crash in /home/alice/secret/save.sav",
        .reason = R"(Fatal fault under /Users/bob/Desktop/file and C:\Users\charlie\AppData\Local\cfg)",
        .raw_log = "[info] user=alice path=/home/alice/secret/save.sav\n"
                   "[warn] mac=/Users/bob/Desktop/file win=C:\\Users\\charlie\\AppData\\data\n",
        .stack_summary = "#0 0x1000 in /home/alice/build/app",
        .labels = {"bug", "crash"},
        .private_roots = {},
        .sensitive_tokens = {"alice", "bob", "charlie"},
        .extra_attachments = {{"slot0.sav", "NO"},
                              {"assets.zip", "NO"},
                              {"disc.bin", "NO"},
                              {"config_summary.toml", "renderer = \"null\"\npath = \"/home/alice/work\"\n"}},
    };
    const auto built = CreateCrashBundle((tmp / "b1").string(), in, 5u);
    REQUIRE(built);
    CHECK((built->omitted_attachments == 3u && fs::exists(built->share_zip_path) && fs::exists(built->issue_md_path) &&
           built->github_issue_url.starts_with("https://github.com/example/openengine/issues/new?") &&
           built->github_issue_url.size() <= 6000u));
    AssertNoLeaks(built->issue_markdown);
    AssertNoLeaks(built->github_issue_url);
    auto zip = io::MakeZipMount(std::make_shared<io::MemorySource>(fixtures::ReadHostFile(built->share_zip_path)));
    REQUIRE(zip);
    io::Vfs vfs;
    vfs.Add(*zip);
    CHECK(vfs.List("")->size() == 4u);
    for (const StrView e : {"ISSUE.md", "crash_meta.toml", "sanitized.log", "config_summary.toml"}) {
        const Str txt = ReadZipEntry(vfs, e);
        CHECK_FALSE(txt.empty());
        AssertNoLeaks(txt);
    }

    // Last-5 retention keeps unrelated file.
    const auto rdir = tmp / "ret";
    fixtures::WriteTextFile(rdir / "keep_me.txt", "do not touch");
    for (int i = 1; i <= 8; ++i) {
        CrashReportInput r;
        r.bundle_id = "20261214-23000" + std::to_string(i);
        r.summary_title = "Crash #" + std::to_string(i);
        r.reason = "synthetic";
        r.raw_log = "log";
        REQUIRE(CreateCrashBundle(rdir.string(), r, 5u));
    }
    for (int i = 1; i <= 8; ++i) {
        const Str id = "20261214-23000" + std::to_string(i);
        CHECK(fs::exists(rdir / (id + ".share.zip")) == (i >= 4));
        CHECK(fs::exists(rdir / (id + ".ISSUE.md")) == (i >= 4));
    }
    CHECK(fs::exists(rdir / "keep_me.txt"));

    // Reject traversal bundle_ids & scrub space usernames.
    for (const StrView bad : {"../escape", "sub/dir", "bad\\slash"}) {
        CrashReportInput b;
        b.bundle_id = Str(bad);
        CHECK_FALSE(CreateCrashBundle(tmp.string(), b, 5u).has_value());
    }
    CrashReportInput sp;
    sp.bundle_id = "20261215-001500-spaces";
    sp.summary_title = "Crash under /home/John Doe/save.sav";
    sp.reason = R"(mac=/Users/Jane Smith/cfg win=C:\Users\John Doe\AppData\file)";
    sp.raw_log = "/home/John Doe/work/log.txt\n/Users/Jane Smith/Library/a\nC:\\Users\\John Doe\\AppData\\b\n";
    const auto sp_res = CreateCrashBundle(tmp.string(), sp, 5u);
    REQUIRE(sp_res);
    CHECK((!sp_res->issue_markdown.contains("John Doe") && !sp_res->issue_markdown.contains("Jane Smith") &&
           !sp_res->github_issue_url.contains("John") && !sp_res->github_issue_url.contains("Jane")));
    io::Vfs svfs;
    svfs.Add(*io::MakeZipMount(std::make_shared<io::MemorySource>(fixtures::ReadHostFile(sp_res->share_zip_path))));
    const Str slog = ReadZipEntry(svfs, "sanitized.log");
    CHECK((!slog.contains("John Doe") && !slog.contains("Jane Smith") && slog.contains("<HOME>/work/log.txt")));
}

TEST_CASE("perf_primitives: RuntimePerfConfig, BoundedLRUCache, AsyncTextureDecoder, and SIMD kernels") {
    // 1. RuntimePerfConfig.
    auto check_clamped = [](const RuntimePerfConfig& c) {
        CHECK((!c.high_hz_interpolation && !c.late_latch_input && !c.async_save_compression && !c.predictive_prefetch &&
               !c.mod_live_reload && c.present_hz == 60u));
    };
    auto det = RuntimePerfConfig::Fluid(240u);
    CHECK((det.high_hz_interpolation && det.late_latch_input && det.async_save_compression && det.predictive_prefetch &&
           det.mod_live_reload && det.present_hz == 240u));
    det.deterministic_mode = true;
    check_clamped(det.Effective());
    auto van = RuntimePerfConfig::Fluid(144u);
    van.vanilla_mode = true;
    check_clamped(van.Effective());

    constexpr usize kMiB = usize{1024} * 1024u;
    for (const auto& [ram, mib] : std::array<std::pair<u64, usize>, 7>{
             {{0u, 16u}, {1024u, 4u}, {2048u, 4u}, {4096u, 16u}, {8192u, 32u}, {16384u, 64u}, {32768u, 64u}}})
        CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(ram) == mib * kMiB);
    CHECK(RuntimePerfConfig{}.WithSystemRamMb(1024u).Effective().lru_cache_budget_bytes == 4u * kMiB);
    CHECK(RuntimePerfConfig::Fluid(90u).WithSystemRamMb(16384u).Effective().texture_cache_budget_bytes == 64u * kMiB);

    // 2. BoundedLRUCache: dual budget, tombstone cleanup, overflow-safe byte accounting.
    BoundedLRUCache<u32, u32> cache{4u, 300u};
    CHECK((cache.Put(1u, 10u, 100u) && cache.Put(2u, 20u, 100u) && cache.Put(3u, 30u, 100u) &&
           cache.BytesUsed() == 300u));
    REQUIRE((cache.find(1u) != nullptr && *cache.find(1u) == 10u));
    CHECK((cache.Put(4u, 40u, 100u) && !cache.contains(2u) && cache.contains(1u) && cache.contains(3u) &&
           cache.contains(4u) && !cache.Put(99u, 990u, 500u) && cache.Stats().evictions == 1u));

    BoundedLRUCache<u32, u32> churn{16u, 0u};
    const usize init_cap = churn.TableCapacity();
    for (u32 i = 0u; i < 20000u; ++i) CHECK(churn.Put(i, i * 3u));
    CHECK((churn.size() == 16u && churn.TableCapacity() == init_cap && !churn.contains(0u) &&
           *churn.find(19999u) == 19999u * 3u));

    constexpr usize kMaxU = std::numeric_limits<usize>::max();
    BoundedLRUCache<u32, u32> bnd{4u, kMaxU};
    BoundedLRUCache<u32, u32> unb{4u, 0u};
    CHECK((bnd.Put(1u, 10u, kMaxU - 100u) && bnd.Put(2u, 20u, 200u) && !bnd.contains(1u) && bnd.BytesUsed() == 200u));
    bnd.clear();
    CHECK((bnd.Put(1u, 10u, kMaxU - 100u) && bnd.Put(2u, 20u, 50u) && bnd.Put(2u, 25u, 200u) && !bnd.contains(1u) &&
           *bnd.find(2u) == 25u && bnd.BytesUsed() == 200u));
    CHECK((unb.Put(1u, 10u, kMaxU - 10u) && unb.Put(2u, 20u, 100u) && !unb.contains(1u) && unb.BytesUsed() == 100u));

    // 3. AsyncTextureDecoder.
    JobSystem jobs{2u};
    AsyncTextureDecoder dec{jobs, 16u, usize{1024} * 1024u};
    std::vector<byte> png(sizeof(kValidPng1x1));
    std::memcpy(png.data(), kValidPng1x1, sizeof(kValidPng1x1));
    CHECK(dec.PrefetchPng("mod.tex.hero"_id, png));
    auto img = dec.WaitFor("mod.tex.hero"_id);
    REQUIRE((img != nullptr && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
    CHECK((!dec.PrefetchPng("mod.tex.hero"_id, png) && dec.TryGet("mod.tex.hero"_id) != nullptr &&
           dec.Invalidate("mod.tex.hero"_id) && dec.TryGet("mod.tex.hero"_id) == nullptr &&
           dec.Stats().completed_decodes == 1u));

    // 4. Pixel & Math batch SIMD kernels across tail lengths 0..67.
    CHECK((CpuFeatures().logical_cores >= 1u && PixelSimdTargetName() != nullptr &&
           math::MathSimdTargetName() != nullptr));
    auto exp5 = [](u16 v5) -> u8 { return static_cast<u8>((static_cast<u32>(v5) * 255u) / 31u); };
    std::vector<u32> pal(256u);
    for (usize i = 0u; i < 256u; ++i)
        pal[i] = static_cast<u32>((i * 3u) & 0xFFu) | (static_cast<u32>((i * 5u) & 0xFFu) << 8u) |
                 (static_cast<u32>((i * 7u) & 0xFFu) << 16u) | (static_cast<u32>(i == 0u ? 0u : 255u) << 24u);
    const Mat4 xf = math::ComposeTrs(Vec3{3.0f, -2.0f, 5.0f},
                                     math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::DegToRad(42.0f)),
                                     Vec3{1.5f, 0.75f, 2.0f});
    const Frustum fr{{Plane{Vec3{1.0f, 0.0f, 0.0f}, 10.0f}, Plane{Vec3{-1.0f, 0.0f, 0.0f}, 10.0f},
                      Plane{Vec3{0.0f, 1.0f, 0.0f}, 10.0f}, Plane{Vec3{0.0f, -1.0f, 0.0f}, 10.0f},
                      Plane{Vec3{0.0f, 0.0f, -1.0f}, -0.1f}, Plane{Vec3{0.0f, 0.0f, 1.0f}, 100.0f}}};

    for (usize n = 0u; n <= 67u; ++n) {
        std::vector<u8> rgb(n * 3u);
        std::vector<u8> dst(n * 4u, 0u);
        std::vector<u8> idx(n);
        std::vector<u8> vis(n, 255u);
        std::vector<u16> s555(n);
        std::vector<f32> fa(n);
        std::vector<f32> fb(n);
        std::vector<f32> fo(n);
        std::vector<f32> cx(n);
        std::vector<f32> cy(n);
        std::vector<f32> cz(n);
        std::vector<f32> rad(n, 1.25f);
        std::vector<Vec3> pi(n);
        std::vector<Vec3> po(n);
        for (usize i = 0u; i < n * 3u; ++i) rgb[i] = static_cast<u8>((i * 37u + 13u) & 0xFFu);
        for (usize i = 0u; i < n; ++i) {
            const f32 fi = static_cast<f32>(i);
            s555[i] = (i % 9u == 0u) ? u16{0u} : static_cast<u16>((i * 211u + 17u) & 0xFFFFu);
            idx[i] = static_cast<u8>((i * 29u + 3u) & 0xFFu);
            fa[i] = fi * 0.25f - 3.0f;
            fb[i] = fi * -0.5f + 7.0f;
            pi[i] = Vec3{fi * 0.1f - 2.0f, fi * -0.2f + 1.0f, fi * 0.15f - 4.0f};
            cx[i] = (i % 3u == 0u) ? 0.0f : (fi - 30.0f);
            cy[i] = (i % 5u == 0u) ? 0.0f : (fi * 2.0f - 20.0f);
            cz[i] = (i % 2u == 0u) ? -10.0f : 15.0f;
        }
        UnpackRgb24ToRgba8(rgb.data(), dst.data(), n);
        for (usize p = 0u; p < n; ++p)
            CHECK((dst[p * 4u] == rgb[p * 3u] && dst[p * 4u + 1u] == rgb[p * 3u + 1u] &&
                   dst[p * 4u + 2u] == rgb[p * 3u + 2u] && dst[p * 4u + 3u] == 0xFFu));

        for (const bool zt : {false, true}) {
            UnpackRgb555ToRgba8(s555.data(), dst.data(), n, zt);
            for (usize p = 0u; p < n; ++p) {
                const u16 w = s555[p];
                if (zt && w == 0u)
                    CHECK((dst[p * 4u] == 0u && dst[p * 4u + 1u] == 0u && dst[p * 4u + 2u] == 0u &&
                           dst[p * 4u + 3u] == 0u));
                else
                    CHECK((dst[p * 4u] == exp5(static_cast<u16>(w & 31u)) &&
                           dst[p * 4u + 1u] == exp5(static_cast<u16>((w >> 5u) & 31u)) &&
                           dst[p * 4u + 2u] == exp5(static_cast<u16>((w >> 10u) & 31u)) && dst[p * 4u + 3u] == 0xFFu));
            }
        }
        ExpandClut8ToRgba8(idx.data(), pal.data(), dst.data(), n);
        for (usize p = 0u; p < n; ++p) {
            u32 got = 0u;
            std::memcpy(&got, dst.data() + p * 4u, sizeof(u32));
            CHECK(got == pal[idx[p]]);
        }
        math::LerpF32Batch(fa.data(), fb.data(), fo.data(), n, 0.37f);
        math::TransformPointsMat4Batch(xf, pi.data(), po.data(), n);
        math::CullSpheresFrustumBatch(fr, cx.data(), cy.data(), cz.data(), rad.data(), vis.data(), n);
        for (usize i = 0u; i < n; ++i) {
            CHECK(fo[i] == doctest::Approx(fa[i] + (fb[i] - fa[i]) * 0.37f).epsilon(1e-5f));
            const Vec4 ep = xf * Vec4{pi[i], 1.0f};
            CHECK((po[i].x == doctest::Approx(ep.x).epsilon(1e-4f) && po[i].y == doctest::Approx(ep.y).epsilon(1e-4f) &&
                   po[i].z == doctest::Approx(ep.z).epsilon(1e-4f)));
            CHECK(vis[i] == (fr.Intersects(Sphere{Vec3{cx[i], cy[i], cz[i]}, rad[i]}) ? u8{1u} : u8{0u}));
        }
    }
    std::vector<u8> fsrc(320u * 240u * 3u, 0x5Au);
    std::vector<u8> fdst(320u * 240u * 4u, 0u);
    UnpackRgb24ToRgba8(fsrc.data(), fdst.data(), 320u * 240u);
    CHECK((fdst[0] == 0x5Au && fdst[3] == 0xFFu && fdst.back() == 0xFFu));
}

TEST_CASE("state_slots: envelope round-trip, legacy rejection, safe-boundary queue, policy, and achievements") {
    constexpr usize kThumbBytes = usize{io::kStateThumbWidth} * usize{io::kStateThumbHeight} * 3u;
    constexpr u64 kToggleDigest = 0xA1B2C3D4E5F60718ULL;
    constexpr u64 kTimestampUtc = 1767000000ULL;
    const Str disc_sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

    std::vector<byte> thumb(kThumbBytes);
    for (usize i = 0u; i < kThumbBytes; ++i) {
        thumb[i] = static_cast<byte>((i * 17u + 5u) & 0xFFu);
    }

    // 1. Round-trip all 10 user slots + suspend + auto-backup with 160x120 RGB thumbnail.
    std::vector<u32> tested_slots;
    tested_slots.reserve(usize{io::kStateSlotCount} + 2u);
    for (u32 s = 0u; s < io::kStateSlotCount; ++s) tested_slots.push_back(s);
    tested_slots.push_back(io::kSuspendSlotIndex);
    tested_slots.push_back(io::kAutoBackupSlotIndex);

    for (const u32 slot : tested_slots) {
        io::StateSlotEnvelope env{
            .schema_version = io::kStateSlotSchemaVersion,
            .slot_index = slot,
            .disc_sha256 = disc_sha,
            .toggle_digest = kToggleDigest,
            .enabled_mod_ids = {"core.base", "pack.alpha"},
            .timestamp_utc = kTimestampUtc + u64{slot},
            .thumb_w = io::kStateThumbWidth,
            .thumb_h = io::kStateThumbHeight,
            .thumb_rgb = thumb,
            .payload = {byte{0x11u}, byte{0x22u}, static_cast<byte>(slot & 0xFFu), byte{0x44u}},
        };
        const auto encoded = io::EncodeStateSlotEnvelope(env);
        REQUIRE(encoded.has_value());
        const auto decoded = io::DecodeStateSlotEnvelope(*encoded, disc_sha, kToggleDigest);
        REQUIRE(decoded.has_value());
        CHECK((decoded->slot_index == slot && decoded->disc_sha256 == disc_sha &&
               decoded->toggle_digest == kToggleDigest && decoded->enabled_mod_ids == env.enabled_mod_ids &&
               decoded->timestamp_utc == env.timestamp_utc && decoded->thumb_w == io::kStateThumbWidth &&
               decoded->thumb_h == io::kStateThumbHeight && decoded->thumb_rgb == thumb &&
               decoded->payload == env.payload));
    }

    // 2. Corruption, disc/toggle mismatch, and parameterized legacy snapshot rejection.
    const io::StateSlotEnvelope sample_env{
        .slot_index = 2u,
        .disc_sha256 = disc_sha,
        .toggle_digest = kToggleDigest,
        .enabled_mod_ids = {"core.base"},
        .timestamp_utc = kTimestampUtc,
        .thumb_w = io::kStateThumbWidth,
        .thumb_h = io::kStateThumbHeight,
        .thumb_rgb = thumb,
        .payload = {byte{0xAAu}, byte{0xBBu}},
    };
    const auto sample_bytes = io::EncodeStateSlotEnvelope(sample_env);
    REQUIRE(sample_bytes.has_value());

    auto corrupted = *sample_bytes;
    corrupted[corrupted.size() / 2u] ^= byte{0x55u};
    CHECK(io::DecodeStateSlotEnvelope(corrupted).error() == io::StateSlotError::ChecksumMismatch);
    CHECK(io::DecodeStateSlotEnvelope(*sample_bytes, "ffffffff", kToggleDigest).error() ==
          io::StateSlotError::DiscMismatch);
    CHECK(io::DecodeStateSlotEnvelope(*sample_bytes, disc_sha, kToggleDigest ^ 1u).error() ==
          io::StateSlotError::ToggleMismatch);

    const Str legacy_blob = "LEGACYSNAP_v0_raw_machine_dump";
    const ByteSpan legacy_span = std::as_bytes(std::span{legacy_blob.data(), legacy_blob.size()});
    const std::array<StrView, 2> legacy_magics{"OLDEMU", "LEGACYSNAP"};
    CHECK(io::DecodeStateSlotEnvelope(legacy_span, {}, 0u, legacy_magics).error() ==
          io::StateSlotError::UnsupportedLegacySnapshot);

    // 3. Explicit startup load always outranks suspend slot.
    CHECK(io::SelectStartupRestoreSlot(u32{3u}, true) == Opt<u32>{3u});
    CHECK(io::SelectStartupRestoreSlot(u32{0u}, false) == Opt<u32>{0u});
    CHECK(io::SelectStartupRestoreSlot(std::nullopt, true) == Opt<u32>{io::kSuspendSlotIndex});
    CHECK_FALSE(io::SelectStartupRestoreSlot(std::nullopt, false).has_value());

    // 4. SafeBoundaryQueue: safe-tick dispatch, 8s save timeout, 60s load timeout, and cancel.
    io::SafeBoundaryQueue queue{};
    queue.EnqueueSave(4u);
    CHECK((queue.HasPending() && !queue.TimedOut()));
    CHECK_FALSE(queue.Step(1.0, false).has_value());
    const auto dispatched_save = queue.Step(0.5, true);
    REQUIRE(dispatched_save.has_value());
    CHECK((dispatched_save->first == io::PendingBoundaryOp::Save && dispatched_save->second == 4u &&
           !queue.HasPending() && !queue.TimedOut()));

    queue.EnqueueSave(5u);
    CHECK_FALSE(queue.Step(7.5, false).has_value());
    CHECK((queue.HasPending() && !queue.TimedOut()));
    CHECK_FALSE(queue.Step(0.5, false).has_value());
    CHECK((!queue.HasPending() && queue.TimedOut()));

    queue.EnqueueLoad(6u);
    CHECK_FALSE(queue.Step(59.0, false).has_value());
    CHECK((queue.HasPending() && !queue.TimedOut()));
    CHECK_FALSE(queue.Step(1.0, false).has_value());
    CHECK((!queue.HasPending() && queue.TimedOut()));

    queue.EnqueueLoad(7u);
    queue.Cancel();
    CHECK((!queue.HasPending() && !queue.TimedOut()));

    // 5. IntegrityPolicy locks all 6 surfaces under Hardcore or Vanilla mode.
    const io::IntegrityPolicy open_policy{};
    CHECK((!open_policy.IsRestricted() && open_policy.AllowsMods() && open_policy.AllowsAssists() &&
           open_policy.AllowsRewind() && open_policy.AllowsStateSlots() && open_policy.AllowsFastForward() &&
           open_policy.AllowsDevMode()));
    for (const io::IntegrityPolicy locked :
         {io::IntegrityPolicy{.vanilla_locked = true}, io::IntegrityPolicy{.hardcore_locked = true}}) {
        CHECK((locked.IsRestricted() && !locked.AllowsMods() && !locked.AllowsAssists() && !locked.AllowsRewind() &&
               !locked.AllowsStateSlots() && !locked.AllowsFastForward() && !locked.AllowsDevMode()));
    }

    // 6. Diagnostic credential redaction never leaks secrets.
    const Str redacted =
        io::RedactCredentialForDiagnostics("Authorization: Bearer super_secret_jwt_999 token=abc123xyz user=ok");
    CHECK((!redacted.contains("super_secret_jwt_999") && !redacted.contains("abc123xyz") &&
           redacted.contains("[REDACTED]") && redacted.contains("user=ok")));

    // 7. AchievementRegistry: durable unlock history vs transient toast queue & resimulation suppression.
    AchievementRegistry ach{};
    REQUIRE(ach.Register({.id = "ach.first"_id, .title = "First"}));
    REQUIRE(ach.Register({.id = "ach.second"_id, .title = "Second"}));
    REQUIRE(ach.Register({.id = "ach.silent"_id, .title = "Silent"}));
    REQUIRE(ach.Register({.id = "ach.guarded"_id, .title = "Guarded"}));

    // Multiple same-frame unlocks drain cleanly.
    CHECK(ach.UnlockGuarded("ach.first", false, false, 10u));
    CHECK(ach.UnlockGuarded("ach.second", false, false, 10u));
    std::vector<Str> toasts;
    ach.DrainAllToasts(toasts);
    REQUIRE(toasts.size() == 2u);
    CHECK((toasts[0] == "ach.first" && toasts[1] == "ach.second" && !ach.HasPendingToasts()));

    // Notifications disabled: durable unlock still records without enqueuing toast.
    ach.SetNotificationsEnabled(false);
    CHECK_FALSE(ach.NotificationsEnabled());
    CHECK(ach.UnlockGuarded("ach.silent", false, false, 20u));
    CHECK(ach.IsUnlocked("ach.silent"_id));
    toasts.clear();
    ach.DrainAllToasts(toasts);
    CHECK(toasts.empty());

    // Resimulation and synthetic warp suppress both durable unlock and toast.
    ach.SetNotificationsEnabled(true);
    CHECK_FALSE(ach.UnlockGuarded("ach.guarded", true, false, 30u));
    CHECK_FALSE(ach.UnlockGuarded("ach.guarded", false, true, 31u));
    CHECK_FALSE(ach.IsUnlocked("ach.guarded"_id));
    ach.DrainAllToasts(toasts);
    CHECK(toasts.empty());
}

TEST_CASE("qa_attestation: statement_v1_round_trip_and_tamper_detection") {
    const qa::AttestationReport report{
        .commit_sha = "0123456789abcdef0123456789abcdef01234567",
        .builder_id = "ci-linux-x86_64",
        .timestamp_utc = "2026-12-29T16:00:00Z",
        .vulkan_vuid_count = 0u,
        .audio_vanilla_zero_lsb = true,
        .subjects =
            {
                {.name = "engine_client_tests",
                 .sha256 = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},
                {.name = "engine_core_tests",
                 .sha256 = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"},
            },
        .gates =
            {
                {.gate_id = "layer_hygiene",
                 .tier = "tier0",
                 .passed = true,
                 .duration_ms = 142.5,
                 .metric_summary = "0 violations"},
                {.gate_id = "vfx_validator",
                 .tier = "tier1",
                 .passed = true,
                 .duration_ms = 38.25,
                 .metric_summary = "25/25 motifs clean"},
            },
    };

    const Str statement = qa::BuildAttestationStatementJson(report);
    CHECK((statement.contains(qa::kInTotoStatementType) && statement.contains(qa::kDefaultPredicateType) &&
           statement.contains("predicateDigest")));
    CHECK(qa::VerifyAttestationStatementJson(statement));

    // Tamper with gate verdict.
    Str tampered_gate = statement;
    const usize passed_pos = tampered_gate.find("\"passed\":true");
    REQUIRE(passed_pos != Str::npos);
    tampered_gate.replace(passed_pos, 13u, "\"passed\":false");
    CHECK_FALSE(qa::VerifyAttestationStatementJson(tampered_gate));

    // Tamper with Vulkan VUID count.
    Str tampered_vuid = statement;
    const usize vuid_pos = tampered_vuid.find("\"vulkanVuidCount\":0");
    REQUIRE(vuid_pos != Str::npos);
    tampered_vuid.replace(vuid_pos, 19u, "\"vulkanVuidCount\":1");
    CHECK_FALSE(qa::VerifyAttestationStatementJson(tampered_vuid));

    // Tamper with predicate digest or statement type or malformed JSON.
    Str tampered_digest = statement;
    const usize dig_pos = tampered_digest.find(R"("predicateDigest":{"sha256":")");
    REQUIRE(dig_pos != Str::npos);
    const usize hex_idx = dig_pos + 29u;
    tampered_digest[hex_idx] = (tampered_digest[hex_idx] == '0') ? '1' : '0';
    CHECK_FALSE(qa::VerifyAttestationStatementJson(tampered_digest));

    Str tampered_type = statement;
    const usize type_pos = tampered_type.find("Statement/v1");
    REQUIRE(type_pos != Str::npos);
    tampered_type.replace(type_pos, 12u, "Statement/v0");
    CHECK_FALSE(qa::VerifyAttestationStatementJson(tampered_type));
    CHECK_FALSE(qa::VerifyAttestationStatementJson("{not valid json"));
}

TEST_CASE("flight_recorder: zero-alloc ring wraparound, snapshot double-buffer, and self-reproducing crash bundle") {
    const fixtures::TemporaryDirectory tmp_dir;
    const auto crash_root = tmp_dir.Path() / "crashes";

    FlightRecorder rec;
    rec.SetRngSeed(0x123456789ABCDEF0ULL);
    rec.AppendLogLine("[info] boot ok");
    rec.AppendLogLine("[warn] entering test zone");

    // Verify contiguous coalescing and ring wraparound past kSpanRingCapacity.
    constexpr u32 kConfirmBit = 1u << 4u;
    constexpr u32 kRightBit = 1u << 3u;
    for (u64 t = 0u; t < 20u; ++t) {
        const u32 held = (t >= 4u && t < 8u) ? kConfirmBit : ((t >= 10u && t < 15u) ? kRightBit : 0u);
        const u32 edge = (t == 4u) ? kConfirmBit : ((t == 10u) ? kRightBit : 0u);
        rec.RecordFrame(t, held, edge);
    }
    CHECK((rec.TotalRecordedFrames() == 20u && rec.LastTick() == 19u && !rec.Truncated()));

    // Double-buffered snapshot publish + snapshot-relative input formatting.
    const std::vector<byte> snap_v1{byte{0x4Fu}, byte{0x42u}, byte{0x53u}, byte{0x56u}, byte{0x01u}};
    const std::vector<byte> snap_v2{byte{0x4Fu}, byte{0x42u}, byte{0x53u}, byte{0x56u}, byte{0x02u}};
    rec.PublishSnapshot(2u, snap_v1);
    rec.PublishSnapshot(6u, snap_v2);
    u64 active_snap_tick = 0u;
    const ByteSpan active_snap = rec.ActiveSnapshot(active_snap_tick);
    REQUIRE((active_snap_tick == 6u && active_snap.size() == snap_v2.size() && active_snap[4] == byte{0x02u}));

    const Str script = rec.FormatInputScript("engine-replay-v1", true);
    CHECK((script.starts_with("# engine-replay-v1\n") && script.contains("at 0 hold confirm for 2\n") &&
           script.contains("at 4 hold right for 5\n")));

    const Str log_tail = rec.TailLog();
    CHECK((log_tail.contains("boot ok") && log_tail.contains("entering test zone")));

    // Emit self-reproducing crash bundle directory and verify all required artifacts.
    CrashReportInput in{};
    in.bundle_id = "crash-20261230-repro";
    in.app_name = "test_host";
    in.executable_name = "test_host";
    in.platform = "linux";
    in.summary_title = "Simulated fault";
    in.reason = "synthetic fault under /home/alice/game";
    in.raw_log = log_tail;
    in.backtrace_text = "#0 fault_site in /home/alice/bin/test_host\n";
    in.replay_input_script = script;
    in.snapshot_bytes.assign(active_snap.begin(), active_snap.end());
    in.rng_seed = rec.RngSeed();
    in.last_tick = rec.LastTick();
    in.snapshot_tick = active_snap_tick;
    in.emit_repro_directory = true;
    in.sensitive_tokens = {"alice"};

    const auto built = CreateCrashBundle(crash_root.string(), in, 5u);
    REQUIRE(built.has_value());
    CHECK_FALSE(built->bundle_dir.empty());
    CHECK(built->replay_command.contains("--replay-crash"));

    const fs::path bdir(built->bundle_dir);
    CHECK((fs::exists(bdir / "input.txt") && fs::exists(bdir / "snapshot.obsv") && fs::exists(bdir / "backtrace.txt") &&
           fs::exists(bdir / "log.txt") && fs::exists(bdir / "replay.txt") && fs::exists(bdir / "crash_meta.toml")));

    auto read_txt = [](const fs::path& p) {
        const auto bytes = fixtures::ReadHostFile(p);
        return Str(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    };
    const Str replay_txt = read_txt(bdir / "replay.txt");
    CHECK(replay_txt.contains("test_host --replay-crash"));
    const Str bt_txt = read_txt(bdir / "backtrace.txt");
    CHECK((!bt_txt.contains("alice") && !bt_txt.contains("/home/") && bt_txt.contains("has_snapshot: true")));

    // Share zip must never leak binary snapshot.obsv.
    auto zip = io::MakeZipMount(std::make_shared<io::MemorySource>(fixtures::ReadHostFile(built->share_zip_path)));
    REQUIRE(zip.has_value());
    io::Vfs zvfs;
    zvfs.Add(*zip);
    CHECK_FALSE(zvfs.Stat("snapshot.obsv").has_value());
    CHECK((zvfs.Stat("input.txt").has_value() && zvfs.Stat("backtrace.txt").has_value() &&
           zvfs.Stat("replay.txt").has_value()));

    // Stress ring wraparound beyond kSpanRingCapacity without heap allocations.
    FlightRecorder wrap_rec;
    for (u64 i = 0u; i < FlightRecorder::kSpanRingCapacity + 64u; ++i) {
        const u32 bit = (i % 2u == 0u) ? kConfirmBit : kRightBit;
        wrap_rec.RecordFrame(i, bit, bit);
    }
    CHECK((wrap_rec.Truncated() && wrap_rec.SpanCount() == FlightRecorder::kSpanRingCapacity));
}

} // namespace
