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
    u64 steps = 0u;
    for (const auto d : std::array{1ms, 17ms, 0ms, 2ms, 13ms}) steps += clock.Advance(d);
    CHECK((steps == 3u && clock.Remainder() == 6ms && clock.StepDuration() == 9ms &&
           clock.StepSeconds() == doctest::Approx(0.009)));
    constexpr auto kMax = std::chrono::nanoseconds::max();
    FixedStepClock big(kMax);
    CHECK((big.Advance(kMax - 1ns) == 0u && big.Advance(kMax - 1ns) == 1u && big.Advance(2ns) == 1u));
    CHECK_THROWS_AS((void)FixedStepClock(0ns), std::invalid_argument);
    CHECK_THROWS_AS((void)clock.Advance(-1ns), std::invalid_argument);

    const auto t0 = FrameClock::Clock::now();
    FrameClock fc(t0);
    CHECK((fc.Tick(t0 + 16ms) == doctest::Approx(0.016) && fc.Tick(t0 + 2016ms) == doctest::Approx(0.25) &&
           fc.Tick(t0 + 1000ms) == doctest::Approx(0.0) && fc.FrameCount() == 3u &&
           fc.LastDt() == doctest::Approx(0.0) && fc.TotalSeconds() > 0.25 &&
           fc.MaxFrameDt() == doctest::Approx(0.25)));
    fc.Reset(t0 + 5000ms);
    CHECK(fc.Tick(t0 + 5010ms) == doctest::Approx(0.010));

    SleepPreciseNs(0);
    const auto target = std::chrono::steady_clock::now() + 1ms;
    SleepPreciseUntil(target);
    CHECK(std::chrono::steady_clock::now() >= target);
}

TEST_CASE("jobs: parallel_for, pinned, nested wait, scratch/interner, log/trace, and u32 range") {
    JobSystem jobs{4};
    CHECK(jobs.WorkerCount() >= 1u);
    std::vector<u32> out(1024u, 0u);
    jobs.ParallelFor(1024u, 32u, [&](u32 s, u32 e, u32) {
        for (u32 i = s; i < e; ++i) out[i] = i * 2u + 1u;
    });
    CHECK((out[0] == 1u && out[1023] == 2047u));

    struct WorkerPinned final : PinnedTask {
        std::atomic<u32> ran_on{999u};
        explicit WorkerPinned(u32 t) : PinnedTask(t) {}
        void Execute() override { ran_on.store(thread_num, std::memory_order_release); }
    } wp{1u};
    jobs.AddPinnedTask(&wp);
    jobs.WaitForPinnedTask(&wp);
    CHECK((wp.IsComplete() && wp.ran_on.load() == 1u));

    // Nested WaitForTask with 1 worker cannot deadlock.
    {
        JobSystem single{1};
        std::atomic<u64> total{0u};
        single.ParallelFor(8u, 1u, [&](u32 os, u32 oe, u32) {
            for (u32 o = os; o < oe; ++o) {
                single.ParallelFor(16u, 4u,
                                   [&](u32 is, u32 ie, u32) { total.fetch_add(ie - is, std::memory_order_relaxed); });
            }
        });
        CHECK(total.load() == 128u);
    }

    StringInterner interner{usize{4} * 1024 * 1024};
    std::atomic<bool> failed{false};
    jobs.ParallelFor(256u, 4u, [&](u32 s, u32 e, u32) {
        for (u32 i = s; i < e; ++i) {
            ScratchGuard s1 = AcquireScratch();
            const std::array<const VirtualArena*, 1> conf{&s1.Arena()};
            ScratchGuard s2 = AcquireScratch(conf);
            const std::string key = "job_k_" + std::to_string(i % 32u);
            if (&s1.Arena() == &s2.Arena() ||
                interner.Resolve(interner.Intern(s1.Arena().DupString(key).View())).View() != key) {
                failed.store(true, std::memory_order_relaxed);
                return;
            }
        }
    });
    CHECK((!failed.load() && interner.Count() == 32u));

    g_log_count.store(0u);
    g_trace_begins.store(0u);
    g_trace_ends.store(0u);
    SetStructuredLogSink(&TestLogSink, nullptr);
    SetLogLevel(LogLevel::Warn);
    ENGINE_LOG_INFO("jobs", "filtered_out");
    ENGINE_LOG_WARN("jobs", "emitted_warn");
    ENGINE_LOG_ERROR("jobs", "emitted_err");
    SetStructuredLogSink(nullptr, nullptr);
    SetLogLevel(LogLevel::Info);
    SetTraceHooks(&TestTraceBegin, &TestTraceEnd);
    {
        ENGINE_TRACE_ZONE("outer");
    }
    SetTraceHooks(nullptr, nullptr);
    CHECK((g_log_count.load() == 2u && g_trace_begins.load() == 1u && g_trace_ends.load() == 1u));

    constexpr u32 kMaxU32 = std::numeric_limits<u32>::max();
    struct RangeSumTask final : TaskSet {
        std::atomic<u64> covered{0u};
        RangeSumTask() noexcept : TaskSet(kMaxU32, 0x4000'0000u) {}
        void ExecuteRange(u32 s, u32 e, u32) override { covered.fetch_add(u64{e} - u64{s}, std::memory_order_relaxed); }
    } rt{};
    jobs.AddTaskSet(&rt);
    jobs.WaitForTask(&rt);
    CHECK(rt.covered.load() == u64{kMaxU32});
}

TEST_CASE("rng: Xoshiro256PlusPlus serialization, jump, split, and RNGHub isolation") {
    Xoshiro256PlusPlus a{123456789ULL};
    Xoshiro256PlusPlus b{123456789ULL};
    for (int i = 0; i < 16; ++i) CHECK(a.NextU64() == b.NextU64());
    CHECK((a.Range(10u, 20u) >= 10u && a.Range(7u, 7u) == 7u));
    Xoshiro256PlusPlus z{Xoshiro256PlusPlus::State{0, 0, 0, 0}};
    CHECK(z.NextU64() != 0u);

    const auto wire = a.SerializeState();
    auto restored = Xoshiro256PlusPlus::FromBytes(wire);
    REQUIRE(restored);
    CHECK(restored->NextU64() == a.NextU64());
    std::array<byte, 32> all_zero{};
    CHECK_FALSE(Xoshiro256PlusPlus::FromBytes(all_zero).has_value());
    CHECK_FALSE(a.DeserializeState(ByteSpan{wire.data(), 16u}));

    Xoshiro256PlusPlus ja{42ULL}, jb{42ULL};
    ja.Jump();
    for (int i = 0; i < 10; ++i) {
        (void)ja.NextU64();
        (void)jb.NextU64();
    }
    jb.Jump();
    CHECK(ja.GetState() == jb.GetState());
    ja.LongJump();
    CHECK(ja.GetState() != jb.GetState());

    RNGHub h1{77777ULL}, h2{77777ULL};
    for (int i = 0; i < 64; ++i) (void)h1.FxCosmetic().NextU64();
    CHECK((h1.Battle().NextU64() == h2.Battle().NextU64() && h1.Drops().NextU64() == h2.Drops().NextU64() &&
           h1.Encounter().NextU64() == h2.Encounter().NextU64() && h1.Ai().NextU64() == h2.Ai().NextU64() &&
           h1.Minigame().NextU64() == h2.Minigame().NextU64()));
    RNGHub oa{998877ULL}, ob{998877ULL}, rest{123ULL};
    (void)oa.Stream("alpha"_id).NextU64();
    (void)oa.Stream("beta"_id).NextU64();
    (void)ob.Stream("beta"_id).NextU64();
    (void)ob.Stream("alpha"_id).NextU64();
    const auto ba = oa.SerializeStreams();
    REQUIRE((ba == ob.SerializeStreams() && rest.DeserializeStreams(998877ULL, ba)));
    CHECK(rest.Stream("alpha"_id).NextU64() == oa.Stream("alpha"_id).NextU64());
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
    CHECK((built->omitted_attachments == 3u && fs::exists(built->share_zip_path) &&
           built->github_issue_url.size() <= 6000u));
    AssertNoLeaks(built->issue_markdown);
    AssertNoLeaks(built->github_issue_url);
    auto zip = io::MakeZipMount(std::make_shared<io::MemorySource>(fixtures::ReadHostFile(built->share_zip_path)));
    REQUIRE(zip);
    io::Vfs vfs;
    vfs.Add(*zip);
    CHECK(vfs.List("")->size() == 4u);
    for (const StrView e : {"ISSUE.md", "crash_meta.toml", "sanitized.log", "config_summary.toml"})
        AssertNoLeaks(ReadZipEntry(vfs, e));

    // Last-5 retention + traversal rejection + space usernames.
    const auto rdir = tmp / "ret";
    fixtures::WriteTextFile(rdir / "keep_me.txt", "keep");
    for (int i = 1; i <= 7; ++i) {
        CrashReportInput r;
        r.bundle_id = "20261214-23000" + std::to_string(i);
        r.summary_title = "Crash";
        r.reason = "synthetic";
        r.raw_log = "log";
        REQUIRE(CreateCrashBundle(rdir.string(), r, 5u));
    }
    CHECK((!fs::exists(rdir / "20261214-230001.share.zip") && fs::exists(rdir / "20261214-230007.share.zip") &&
           fs::exists(rdir / "keep_me.txt")));
    for (const StrView bad : {"../escape", "sub/dir", "bad\\slash"}) {
        CrashReportInput b;
        b.bundle_id = Str(bad);
        CHECK_FALSE(CreateCrashBundle(tmp.string(), b, 5u).has_value());
    }
    CrashReportInput sp;
    sp.bundle_id = "20261215-001500-spaces";
    sp.summary_title = "Crash under /home/John Doe/save.sav";
    sp.reason = R"(mac=/Users/Jane Smith/cfg win=C:\Users\John Doe\AppData\file)";
    sp.raw_log = "/home/John Doe/work/log.txt\n";
    const auto sp_res = CreateCrashBundle(tmp.string(), sp, 5u);
    REQUIRE(sp_res);
    CHECK((!sp_res->issue_markdown.contains("John Doe") && !sp_res->issue_markdown.contains("Jane Smith")));
}

TEST_CASE("perf_primitives: RuntimePerfConfig, BoundedLRUCache, AsyncTextureDecoder, and SIMD kernels") {
    auto det = RuntimePerfConfig::Fluid(240u);
    det.deterministic_mode = true;
    const auto eff = det.Effective();
    CHECK((!eff.high_hz_interpolation && !eff.late_latch_input && eff.present_hz == 60u &&
           det.WithSystemRamMb(1024u).Effective().lru_cache_budget_bytes > 0u));
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(1024u) == 4u * 1024u * 1024u);

    BoundedLRUCache<u32, u32> cache{4u, 300u};
    CHECK((cache.Put(1u, 10u, 100u) && cache.Put(2u, 20u, 100u) && cache.Put(3u, 30u, 100u) &&
           cache.TableCapacity() >= 4u && cache.Stats().hits == 0u));
    REQUIRE((cache.find(1u) != nullptr && *cache.find(1u) == 10u));
    CHECK((cache.Put(4u, 40u, 100u) && !cache.contains(2u) && !cache.Put(99u, 990u, 500u)));
    constexpr usize kMaxU = std::numeric_limits<usize>::max();
    BoundedLRUCache<u32, u32> bnd{4u, kMaxU};
    CHECK((bnd.Put(1u, 10u, kMaxU - 100u) && bnd.Put(2u, 20u, 200u) && !bnd.contains(1u) && bnd.BytesUsed() == 200u));

    JobSystem jobs{2u};
    AsyncTextureDecoder dec{jobs, 16u, usize{1024} * 1024u};
    std::vector<byte> png(sizeof(kValidPng1x1));
    std::memcpy(png.data(), kValidPng1x1, sizeof(kValidPng1x1));
    CHECK(dec.PrefetchPng("mod.tex.hero"_id, png));
    auto img = dec.WaitFor("mod.tex.hero"_id);
    REQUIRE((img != nullptr && img->width == 1u && img->height == 1u && dec.Stats().completed_decodes >= 1u));
    CHECK((dec.Invalidate("mod.tex.hero"_id) && dec.TryGet("mod.tex.hero"_id) == nullptr &&
           math::MathSimdTargetName() != nullptr && PixelSimdTargetName() != nullptr));

    auto exp5 = [](u16 v5) -> u8 { return static_cast<u8>((static_cast<u32>(v5) * 255u) / 31u); };
    std::vector<u32> pal(256u);
    for (usize i = 0u; i < 256u; ++i) pal[i] = static_cast<u32>(i | (0xFFu << 24u));
    const Mat4 xf = math::ComposeTrs(Vec3{3.0f, -2.0f, 5.0f},
                                     math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::DegToRad(42.0f)),
                                     Vec3{1.5f, 0.75f, 2.0f});
    const Frustum fr{{Plane{Vec3{1.0f, 0.0f, 0.0f}, 10.0f}, Plane{Vec3{-1.0f, 0.0f, 0.0f}, 10.0f},
                      Plane{Vec3{0.0f, 1.0f, 0.0f}, 10.0f}, Plane{Vec3{0.0f, -1.0f, 0.0f}, 10.0f},
                      Plane{Vec3{0.0f, 0.0f, -1.0f}, -0.1f}, Plane{Vec3{0.0f, 0.0f, 1.0f}, 100.0f}}};

    for (const usize n : {usize{0u}, usize{1u}, usize{7u}, usize{16u}, usize{33u}, usize{67u}}) {
        std::vector<u8> rgb(n * 3u, 0x5Au), dst(n * 4u, 0u), idx(n, 7u), vis(n, 255u);
        std::vector<u16> s555(n, 0x1234u);
        std::vector<f32> fa(n, 1.0f), fb(n, 5.0f), fo(n), cx(n, 0.0f), cy(n, 0.0f), cz(n, -10.0f), rad(n, 1.25f);
        std::vector<Vec3> pi(n, Vec3{1.0f, 2.0f, 3.0f}), po(n);
        if (n > 0u) s555[0] = 0u;
        UnpackRgb24ToRgba8(rgb.data(), dst.data(), n);
        if (n > 0u) CHECK((dst[0] == 0x5Au && dst[3] == 0xFFu));
        UnpackRgb555ToRgba8(s555.data(), dst.data(), n, true);
        if (n > 0u) CHECK(dst[3] == 0u);
        if (n > 1u) CHECK(dst[4] == exp5(0x1234u & 31u));
        ExpandClut8ToRgba8(idx.data(), pal.data(), dst.data(), n);
        if (n > 0u) {
            u32 got = 0u;
            std::memcpy(&got, dst.data(), sizeof(u32));
            CHECK(got == pal[7u]);
        }
        math::LerpF32Batch(fa.data(), fb.data(), fo.data(), n, 0.25f);
        math::TransformPointsMat4Batch(xf, pi.data(), po.data(), n);
        math::CullSpheresFrustumBatch(fr, cx.data(), cy.data(), cz.data(), rad.data(), vis.data(), n);
        if (n > 0u) {
            const Vec4 ep = xf * Vec4{pi[0], 1.0f};
            CHECK((fo[0] == doctest::Approx(2.0f) && po[0].x == doctest::Approx(ep.x).epsilon(1e-4f) && vis[0] == 1u));
        }
    }
}

TEST_CASE("state_slots, qa_attestation, and flight_recorder") {
    constexpr usize kThumbBytes = usize{io::kStateThumbWidth} * usize{io::kStateThumbHeight} * 3u;
    const Str disc_sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const io::StateSlotEnvelope env{
        .slot_index = 2u,
        .disc_sha256 = disc_sha,
        .toggle_digest = 0xA1B2C3D4E5F60718ULL,
        .enabled_mod_ids = {"core.base"},
        .timestamp_utc = 1767000000ULL,
        .thumb_w = io::kStateThumbWidth,
        .thumb_h = io::kStateThumbHeight,
        .thumb_rgb = std::vector<byte>(kThumbBytes, byte{0x33u}),
        .payload = {byte{0xAAu}, byte{0xBBu}},
    };
    const auto enc = io::EncodeStateSlotEnvelope(env);
    REQUIRE(enc);
    const auto dec = io::DecodeStateSlotEnvelope(*enc, disc_sha, env.toggle_digest);
    REQUIRE((dec && dec->payload == env.payload));
    auto corrupt = *enc;
    corrupt[corrupt.size() / 2u] ^= byte{0x55u};
    CHECK(io::DecodeStateSlotEnvelope(corrupt).error() == io::StateSlotError::ChecksumMismatch);
    CHECK(io::DecodeStateSlotEnvelope(*enc, "ffffffff", env.toggle_digest).error() == io::StateSlotError::DiscMismatch);
    CHECK(io::DecodeStateSlotEnvelope(*enc, disc_sha, env.toggle_digest ^ 1u).error() ==
          io::StateSlotError::ToggleMismatch);
    const Str legacy = "LEGACYSNAP_v0";
    CHECK(io::DecodeStateSlotEnvelope(std::as_bytes(std::span{legacy}), {}, 0u, std::array<StrView, 1>{"LEGACYSNAP"})
              .error() == io::StateSlotError::UnsupportedLegacySnapshot);

    io::SafeBoundaryQueue q{};
    q.EnqueueSave(4u);
    CHECK((q.HasPending() && !q.Step(1.0, false) && q.Step(0.5, true)->second == 4u));
    q.EnqueueLoad(6u);
    q.Cancel();
    CHECK_FALSE(q.HasPending());
    q.EnqueueSave(5u);
    CHECK((!q.Step(8.0, false) && q.TimedOut()));
    CHECK(io::SelectStartupRestoreSlot(Opt<u32>{2u}, false) == Opt<u32>{2u});
    const io::IntegrityPolicy hc{.hardcore_locked = true};
    CHECK((hc.IsRestricted() && !hc.AllowsMods() && !hc.AllowsRewind() && !hc.AllowsDevMode() && !hc.AllowsAssists() &&
           !hc.AllowsStateSlots() && !hc.AllowsFastForward()));
    const Str red = io::RedactCredentialForDiagnostics("Authorization: Bearer secret_jwt token=abc123 user=ok");
    CHECK((!red.contains("secret_jwt") && !red.contains("abc123") && red.contains("user=ok")));

    AchievementRegistry ach{};
    REQUIRE(ach.Register({.id = "ach.g"_id, .title = "G"}));
    CHECK_FALSE(ach.UnlockGuarded("ach.g", true, false, 30u));
    CHECK_FALSE(ach.UnlockGuarded("ach.g", false, true, 31u));
    CHECK_FALSE(ach.IsUnlocked("ach.g"_id));

    // QA attestation tamper detection.
    const qa::AttestationReport rep{
        .commit_sha = "0123456789abcdef0123456789abcdef01234567",
        .builder_id = "ci-linux-x86_64",
        .timestamp_utc = "2026-12-29T16:00:00Z",
        .vulkan_vuid_count = 0u,
        .audio_vanilla_zero_lsb = true,
        .subjects = {{.name = "engine_core_tests", .sha256 = Str(64u, 'a')}},
        .gates =
            {{.gate_id = "layer_hygiene", .tier = "tier0", .passed = true, .duration_ms = 10.0, .metric_summary = "0"}},
    };
    const Str stmt = qa::BuildAttestationStatementJson(rep);
    CHECK(qa::VerifyAttestationStatementJson(stmt));
    Str tamp = stmt;
    tamp.replace(tamp.find("\"passed\":true"), 13u, "\"passed\":false");
    CHECK_FALSE(qa::VerifyAttestationStatementJson(tamp));
    CHECK_FALSE(qa::VerifyAttestationStatementJson("{bad json"));

    // FlightRecorder wraparound & share-zip snapshot exclusion.
    const fixtures::TemporaryDirectory tmp_dir;
    FlightRecorder rec;
    rec.SetRngSeed(0x123456789ABCDEF0ULL);
    rec.AppendLogLine("[info] boot ok");
    for (u64 t = 0u; t < 16u; ++t) rec.RecordFrame(t, (t >= 4u && t < 8u) ? (1u << 4u) : 0u, t == 4u ? (1u << 4u) : 0u);
    const std::vector<byte> snap{byte{0x4Fu}, byte{0x42u}, byte{0x53u}, byte{0x56u}, byte{0x02u}};
    rec.PublishSnapshot(6u, snap);
    CrashReportInput ci{};
    ci.bundle_id = "crash-repro";
    ci.app_name = "test_host";
    ci.executable_name = "test_host";
    ci.platform = "linux";
    ci.summary_title = "Fault";
    ci.reason = "fault under /home/alice/game";
    ci.raw_log = rec.TailLog();
    ci.backtrace_text = "#0 in /home/alice/bin/test_host\n";
    ci.replay_input_script = rec.FormatInputScript("engine-replay-v1", true);
    ci.snapshot_bytes = snap;
    ci.emit_repro_directory = true;
    ci.sensitive_tokens = {"alice"};
    const auto built = CreateCrashBundle((tmp_dir.Path() / "crashes").string(), ci, 5u);
    REQUIRE(built);
    CHECK(fs::exists(fs::path(built->bundle_dir) / "snapshot.obsv"));
    auto zip = io::MakeZipMount(std::make_shared<io::MemorySource>(fixtures::ReadHostFile(built->share_zip_path)));
    REQUIRE(zip);
    io::Vfs zvfs;
    zvfs.Add(*zip);
    CHECK((!zvfs.Stat("snapshot.obsv").has_value() && zvfs.Stat("input.txt").has_value()));

    FlightRecorder wrap;
    for (u64 i = 0u; i < FlightRecorder::kSpanRingCapacity + 16u; ++i) wrap.RecordFrame(i, (i & 1u) ? 1u : 2u, 1u);
    CHECK((wrap.Truncated() && wrap.SpanCount() == FlightRecorder::kSpanRingCapacity &&
           wrap.TotalRecordedFrames() == FlightRecorder::kSpanRingCapacity + 16u));
}

} // namespace
