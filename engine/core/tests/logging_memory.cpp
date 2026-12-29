#include <engine/core/hardware_caps.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/arena_resource.hpp>
#include <engine/core/memory/context.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/dynlib.hpp>

#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <memory_resource>
#include <new>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace core;
using namespace core::memory;
using namespace platform::os;

struct CapturedRecord {
    LogChannel channel;
    LogLevel level;
    Str channel_name, message;
    u64 sequence;
    u32 line;
};

void CaptureSink(const LogRecord& r, void* ud) {
    static_cast<std::vector<CapturedRecord>*>(ud)->push_back(
        {r.channel, r.level, Str(r.channel_name.View()), Str(r.message.View()), r.sequence, r.line});
}

struct ScopedLogReset {
    ~ScopedLogReset() {
        SetStructuredLogSink(nullptr, nullptr);
        ResetLogLevels();
    }
};

struct PodRecord {
    u64 id = 0u;
    f32 x = 0.0f, y = 0.0f;
};

TEST_CASE("logging_memory: structured channels, filtering, and file sink") {
    ScopedLogReset guard;
    std::vector<CapturedRecord> recs;
    ResetLogLevels();
    SetStructuredLogSink(&CaptureSink, &recs);

    constexpr std::array<std::pair<LogChannel, StrView>, kLogChannelCount> kCh = {{
        {LogChannel::Engine, "engine"},
        {LogChannel::Rhi, "rhi"},
        {LogChannel::Audio, "audio"},
        {LogChannel::Vfs, "vfs"},
        {LogChannel::Mods, "mods"},
        {LogChannel::Game, "game"},
        {LogChannel::Field, "field"},
        {LogChannel::Battle, "battle"},
        {LogChannel::Scenario, "scenario"},
        {LogChannel::HotReload, "hotreload"},
    }};
    static_assert(kLogChannelCount == 10u);
    for (const auto& [ch, name] : kCh) {
        CHECK(LogChannelName(ch).View() == name);
        CHECK(ParseLogChannel(name) == ch);
    }

    REQUIRE(ApplyLogFilter("warn, hotreload=trace; battle=debug, audio=off"));
    CHECK((GetLogLevel() == LogLevel::Warn && EffectiveLogLevel(LogChannel::Engine) == LogLevel::Warn &&
           EffectiveLogLevel(LogChannel::HotReload) == LogLevel::Trace &&
           EffectiveLogLevel(LogChannel::Battle) == LogLevel::Debug &&
           EffectiveLogLevel(LogChannel::Audio) == LogLevel::Off));
    CHECK_FALSE(ApplyLogFilter("warn,not_a_channel=debug"));
    CHECK(EffectiveLogLevel(LogChannel::HotReload) == LogLevel::Trace);

    int side_effect = 0;
    auto make_msg = [&] {
        ++side_effect;
        return Str("nope");
    };
    ENGINE_LOG_CH_INFO(LogChannel::Engine, make_msg());
    ENGINE_LOG_CH_ERROR(LogChannel::Audio, make_msg());
    CHECK(side_effect == 0);

    ENGINE_LOG_CH_WARN(LogChannel::Engine, "engine_warn");
    ENGINE_LOG_CH_TRACE(LogChannel::HotReload, "reload_trace");
    ENGINE_LOG_CH_DEBUG(LogChannel::Battle, "battle_debug");
    ENGINE_LOG_CH_INFO(LogChannel::Field, "field_filtered");
    ENGINE_LOG_CH_ERROR(LogChannel::Scenario, "scenario_error");
    REQUIRE(recs.size() == 4u);
    CHECK((recs[0].channel == LogChannel::Engine && recs[0].channel_name == "engine" &&
           recs[0].level == LogLevel::Warn && recs[0].message == "engine_warn" && recs[0].line > 0u));
    CHECK((recs[1].channel == LogChannel::HotReload && recs[1].level == LogLevel::Trace &&
           recs[1].sequence > recs[0].sequence));
    CHECK((recs[2].channel == LogChannel::Battle && recs[2].level == LogLevel::Debug &&
           recs[2].sequence > recs[1].sequence));
    CHECK((recs[3].channel == LogChannel::Scenario && recs[3].level == LogLevel::Error &&
           recs[3].sequence > recs[2].sequence));

    ClearChannelLogLevel(LogChannel::HotReload);
    CHECK((!GetChannelLogLevel(LogChannel::HotReload).has_value() &&
           EffectiveLogLevel(LogChannel::HotReload) == LogLevel::Warn &&
           !ShouldLog(LogChannel::HotReload, LogLevel::Info)));

    SetStructuredLogSink(nullptr, nullptr);
    ResetLogLevels();
    const fixtures::TemporaryDirectory tmp;
    const auto log_path = tmp.Path() / "record.log";
    REQUIRE(SetLogFile(log_path.string()));
    ENGINE_LOG_CH_WARN(LogChannel::Engine, "immediate_warn_probe");
    CHECK(fixtures::ToText(fixtures::ReadHostFile(log_path)).contains("[engine] immediate_warn_probe"));
    ENGINE_LOG_CH_INFO(LogChannel::Engine, "file_sink_probe");
    CloseLogFile();
    const Str contents = fixtures::ToText(fixtures::ReadHostFile(log_path));
    CHECK((contents.contains("[engine] immediate_warn_probe") && contents.contains("[engine] file_sink_probe")));
}

TEST_CASE("logging_memory: hardware capability probing") {
    const CpuCapabilities cpu = ProbeCpuCapabilities();
    CHECK((cpu.logical_cores >= 1u && cpu.cache_line_bytes >= 32u && !CpuSimdLevelName(cpu.simd_level).empty()));

    for (const StrView s :
         {"llvmpipe (LLVM 19.1.7, 256 bits)", "lavapipe", "Microsoft Basic Render Driver", "WARP", "SwiftShader"})
        CHECK(IsSoftwareGpuDriverName(s));
    for (const StrView s : {"NVIDIA GeForce RTX 4090", "AMD Radeon RX 7900 XTX", "Apple M3 Pro", ""})
        CHECK_FALSE(IsSoftwareGpuDriverName(s));

    for (const StrView s : {"AMD Radeon Graphics (RADV VANGOGH)", "AMD Custom GPU 0405", "AMD Radeon 780M Graphics",
                            "AMD Ryzen Z1 Extreme"})
        CHECK(IsHandheldGpuAdapterName(s));
    for (const StrView s : {"NVIDIA GeForce RTX 4090", "AMD Radeon RX 7900 XTX", ""})
        CHECK_FALSE(IsHandheldGpuAdapterName(s));

    for (const StrView s : {"Intel(R) UHD Graphics 620", "Intel(R) Iris(R) Xe Graphics", "AMD Radeon 660M", "Mali-G78",
                            "Adreno (TM) 740"})
        CHECK(IsLowPowerIgpuAdapterName(s));
    for (const StrView s : {"NVIDIA GeForce RTX 4090", "NVIDIA GeForce GTX 1080", "AMD Radeon RX 7900 XTX",
                            "Intel(R) Arc(TM) A770 Graphics", ""})
        CHECK_FALSE(IsLowPowerIgpuAdapterName(s));

    RuntimeCapabilities rt{};
    rt.cpu = cpu;
    rt.gpu.driver_name = "vulkan";
    rt.gpu.adapter_name = "llvmpipe";
    rt.gpu.acceleration = GpuAcceleration::Software;
    rt.gpu.is_constrained = true;
    rt.audio.driver_name = "dummy";
    CHECK((rt.ShouldUseConstrainedGraphics() && rt.RecommendedWorkerThreads() >= 1u &&
           rt.RecommendedWorkerThreads() <= 16u &&
           rt.RecommendedCacheBudgetBytes() >= RuntimePerfConfig::kLowRamBudgetBytes));
    const Str sum = rt.FormatSummary();
    CHECK((sum.contains("host_caps ") && sum.contains("gpu_accel=software") && sum.contains("constrained=1")));
}

TEST_CASE("logging_memory: cross-platform module naming and private temp dir confinement") {
    CHECK((SharedLibExtension(ModulePlatform::Windows) == ".dll" &&
           SharedLibExtension(ModulePlatform::Linux) == ".so" &&
           SharedLibExtension(ModulePlatform::MacOS) == ".dylib"));
    CHECK((SharedLibPrefix(ModulePlatform::Windows).empty() && SharedLibPrefix(ModulePlatform::Linux) == "lib" &&
           SharedLibPrefix(ModulePlatform::MacOS) == "lib"));
    CHECK((FormatModuleFilename("game", ModulePlatform::Windows) == "game.dll" &&
           FormatModuleFilename("game.so", ModulePlatform::Windows) == "game.dll" &&
           FormatModuleFilename("game.DlL", ModulePlatform::Windows) == "game.dll" &&
           FormatModuleFilename("game", ModulePlatform::Linux, false) == "game.so" &&
           FormatModuleFilename("game", ModulePlatform::Linux, true) == "libgame.so" &&
           FormatModuleFilename("game", ModulePlatform::MacOS, false) == "game.dylib" &&
           FormatModuleFilename("game", ModulePlatform::MacOS, true) == "libgame.dylib" &&
           FormatModuleFilename("caf\xc3\xa9", ModulePlatform::Windows) == "caf\xc3\xa9.dll" &&
           FormatModuleFilename("caf\xc3\xa9.DLL", ModulePlatform::Windows) == "caf\xc3\xa9.dll"));

    const auto wc = CandidateModulePaths("game", ModulePlatform::Windows);
    const auto lc = CandidateModulePaths("modules/game", ModulePlatform::Linux);
    const auto mc = CandidateModulePaths("modules/game", ModulePlatform::MacOS);
    REQUIRE((wc.size() >= 2u && lc.size() >= 2u && mc.size() >= 2u));
    CHECK((wc[0] == "game.dll" && wc[1] == "libgame.dll"));
    CHECK((lc[0].ends_with("game.so") && lc[1].ends_with("libgame.so")));
    CHECK((mc[0].ends_with("game.dylib") && mc[1].ends_with("libgame.dylib")));

    const auto src = CreatePrivateTempDir("engine_modname_");
    const auto shd = CreatePrivateTempDir("engine_modname_");
    REQUIRE((src && shd && *src != *shd));
    const auto dir = PathFromUtf8(*src) / std::filesystem::path(u8"東京 module");
    const auto stem = dir / std::filesystem::path(u8"café");
    auto prefixed = dir / std::filesystem::path(u8"libcafé");
    prefixed += SharedLibExtension();
    fixtures::WriteTextFile(prefixed, "module");

    const auto resolved = ResolveModulePath(PathToUtf8(stem));
    REQUIRE(resolved == PathToUtf8(prefixed));
    CHECK(ResolveModulePath(resolved + '\0' + "ignored").empty());
    i64 stamp = 0;
    CHECK(QueryLibraryMtime(resolved, stamp));
    const auto copy = CopyLibraryToShadowDir(resolved, *shd, 1, 1);
    REQUIRE(!copy.empty());
    CHECK(std::filesystem::file_size(PathFromUtf8(copy)) == 6u);
    RemoveLibraryFile(copy);
    CHECK_FALSE(QueryLibraryMtime(copy, stamp));

    auto direct = stem;
    direct += SharedLibExtension();
    REQUIRE(std::filesystem::copy_file(prefixed, direct));
    CHECK((ResolveModulePath(PathToUtf8(stem)) == PathToUtf8(direct) && ResolveModulePath(resolved) == resolved));
    RemovePrivateTempDir(*shd);
    RemovePrivateTempDir(*src);
    CHECK_FALSE(std::filesystem::exists(dir));

    for (const StrView bad : {"../escape_", "/tmp/abs_", "sub/dir_", "..", "foo..bar_", "."})
        CHECK_FALSE(CreatePrivateTempDir(bad).has_value());
    CHECK_FALSE(CreatePrivateTempDir(StrView("bad\0prefix", 10u)).has_value());
#if defined(_WIN32)
    CHECK_FALSE(CreatePrivateTempDir("sub\\dir_").has_value());
    CHECK_FALSE(CreatePrivateTempDir("C:drive_").has_value());
#endif
    const auto ok = CreatePrivateTempDir("engine_safe_tmp_");
    REQUIRE(ok);
    CHECK(std::filesystem::is_directory(PathFromUtf8(*ok)));
    RemovePrivateTempDir(*ok);
}

TEST_CASE("arena: VM reserve/commit/rewind/trim, stack mode, RAII, TLS Scratch, MemoryContext, and PMR") {
    // 1. VM arena reserve, demand commit, zeroed push, DupString, rewind, reset, move, trim, format.
    Arena vm{usize{16} * kBytesPerMiB, kDefaultVirtualCommitGranularity, "test_vm", MemTag::General};
    CHECK((vm.Reserved() >= usize{16} * kBytesPerMiB && vm.Committed() == 0u && vm.Pos() == 0u && vm.empty() &&
           StrView{vm.DebugName()} == "test_vm" && vm.Tag() == MemTag::General));
    auto* rec = vm.Push<PodRecord>(4u);
    REQUIRE(rec != nullptr);
    for (usize i = 0u; i < 4u; ++i) CHECK((rec[i].id == 0u && rec[i].x == 0.0f));
    CHECK((vm.Owns(rec) && vm.Committed() >= kDefaultVirtualCommitGranularity));

    const ArenaMark mark = vm.Mark();
    auto sp = vm.PushSpan<u32>(32u);
    REQUIRE(sp.size() == 32u);
    sp[0] = 0xDEADBEEFu;
    const ZStrView dup = vm.DupString("engine_core_arena");
    CHECK((dup.View() == "engine_core_arena" && dup.CStr()[dup.size()] == '\0' && vm.Owns(dup.data())));
    const usize hw = vm.HighWater();
    vm.Rewind(mark);
    CHECK((vm.Pos() == mark && vm.HighWater() == hw));
    vm.Reset(true);
    CHECK((vm.Pos() == 0u && vm.Committed() == 0u));

    const ZStrView s = vm.AllocString("hello_arena");
    const std::array<u32, 4> src_arr{10u, 20u, 30u, 40u};
    const auto copied = vm.CopySpan(std::span<const u32>{src_arr});
    const ZStrView fmt = vm.Format("hp=%d/%d", 42, 100);
    CHECK((s.View() == "hello_arena" && copied.size() == 4u && copied[3] == 40u && fmt.View() == "hp=42/100"));
    const usize trim_mark = vm.Pos();
    auto* spike = vm.Push<u8>(usize{512} * kBytesPerKiB);
    REQUIRE(spike != nullptr);
    spike[0] = 0xABu;
    CHECK(vm.Committed() >= usize{512} * kBytesPerKiB);
    vm.PopTo(trim_mark);
    vm.Trim(kDefaultVirtualCommitGranularity);
    CHECK((vm.Committed() <= usize{128} * kBytesPerKiB && vm.Committed() >= kDefaultVirtualCommitGranularity &&
           s.View() == "hello_arena" && fmt.View() == "hp=42/100"));
    auto* again = vm.Push<u32>(64u);
    REQUIRE(again != nullptr);
    again[63] = 777u;
    const usize moved_pos = vm.Pos();
    Arena vm2 = std::move(vm);
    CHECK((vm.capacity() == 0u && vm2.Pos() == moved_pos && vm2.Owns(again) && again[63] == 777u)); // NOLINT

    // 2. Fixed buffer mode, Make, Clone, ReallocBytes, FreeLast, ArenaTemp, ArenaResource PMR.
    alignas(64) std::array<byte, 1024> raw{};
    Arena fixed{MutByteSpan{raw}};
    CHECK((fixed.capacity() == raw.size() && fixed.Committed() == raw.size()));
    auto* made = fixed.Make<PodRecord>(PodRecord{42u, 1.5f, -2.5f});
    REQUIRE((made != nullptr && made->id == 42u && made->x == 1.5f));
    CHECK(fixed.Clone(Span<const u32>{src_arr})[3] == 40u);
    auto* buf = static_cast<u32*>(fixed.AllocBytes(4u * sizeof(u32), alignof(u32)));
    REQUIRE(buf != nullptr);
    buf[0] = 1u;
    buf[3] = 4u;
    auto* grown = static_cast<u32*>(fixed.ReallocBytes(buf, 4u * sizeof(u32), 8u * sizeof(u32), alignof(u32)));
    REQUIRE((grown == buf && grown[0] == 1u && grown[3] == 4u && grown[7] == 0u));
    auto* shrunk = static_cast<u32*>(fixed.ReallocBytes(grown, 8u * sizeof(u32), 2u * sizeof(u32), alignof(u32)));
    CHECK((shrunk == buf && fixed.FreeLast(shrunk) && !fixed.FreeLast(shrunk) && fixed.AllocBytes(4096u) == nullptr));

    const usize base_pos = fixed.Pos();
    {
        ArenaTemp tmp{fixed};
        CHECK((&tmp.Arena() == &fixed && tmp.Pos() == base_pos && tmp.Arena().Push<u64>(8u) != nullptr &&
               fixed.Pos() > base_pos));
        ArenaTemp mv = std::move(tmp);
        CHECK(mv.Pos() == base_pos);
    }
    CHECK(fixed.Pos() == base_pos);

    fixed.Reset();
    ArenaResource res{fixed};
    std::pmr::vector<u32> pvec{&res};
    pvec.reserve(32u);
    for (u32 i = 0u; i < 32u; ++i) pvec.push_back(i * 3u);
    std::pmr::string pstr{"bounded_pmr_string", &res};
    CHECK((pvec.size() == 32u && pvec[31] == 93u && fixed.Owns(pvec.data()) && pstr == "bounded_pmr_string"));
    CHECK_THROWS_AS((void)res.allocate(4096u, alignof(u64)), std::bad_alloc);

    // 3. 2-slot TLS Scratch conflict avoidance, thread isolation, and auto-trim.
    {
        auto s0 = Scratch();
        auto* p0 = s0.Arena().Push<u64>(4u);
        REQUIRE(p0 != nullptr);
        p0[0] = 0x1111ULL;
        const std::array<const Arena*, 1> conflicts{&s0.Arena()};
        {
            auto s1 = Scratch(conflicts);
            CHECK(&s1.Arena() != &s0.Arena());
            auto* p1 = s1.Arena().Push<u64>(4u);
            REQUIRE(p1 != nullptr);
            p1[0] = 0x2222ULL;
            CHECK(p0[0] == 0x1111ULL);
        }
        CHECK(Scratch(conflicts).Pos() == 0u);
        const Arena* main_slot = &s0.Arena();
        const Arena* worker_slot = nullptr;
        std::thread([&] {
            auto ws = Scratch();
            worker_slot = &ws.Arena();
            CHECK(ws.Arena().Push<u32>(16u) != nullptr);
        }).join();
        CHECK((worker_slot != nullptr && worker_slot != main_slot));
        auto* sc_spike = s0.Arena().Push<u8>(usize{512} * kBytesPerKiB);
        REQUIRE(sc_spike != nullptr);
        sc_spike[0] = 1u;
        CHECK(s0.Arena().Committed() >= usize{512} * kBytesPerKiB);
    }
    auto check_s0 = Scratch();
    CHECK((check_s0.Arena().Pos() == 0u && check_s0.Arena().Committed() <= kDefaultScratchRetainBytes));

    // 4. Five-tier MemoryContext: FrameArena ping-pong, SceneArena reset/decommit, aligned HeapAlloc.
    MemoryContext mem{{.frame_reserve_bytes = usize{2} * kBytesPerMiB,
                       .scene_reserve_bytes = usize{4} * kBytesPerMiB,
                       .commit_granularity = usize{64} * kBytesPerKiB}};
    auto* f0 = mem.FrameAllocTyped<u32>(32u);
    REQUIRE(f0 != nullptr);
    f0[0] = 99u;
    CHECK(mem.Telemetry().frame_used > 0u);
    mem.BeginFrame();
    CHECK((mem.Telemetry().frame_index == 1u && mem.Telemetry().frame_used == 0u &&
           mem.Telemetry().previous_frame_used > 0u && f0[0] == 99u));
    auto* sb = mem.SceneAllocTyped<u64>(128u);
    REQUIRE(sb != nullptr);
    sb[0] = 0xCAFEULL;
    CHECK((mem.Telemetry().scene_used > 0u && mem.Telemetry().scene_committed >= usize{64} * kBytesPerKiB));
    mem.ResetScene(true);
    CHECK((mem.Telemetry().scene_generation == 1u && mem.Telemetry().scene_used == 0u &&
           mem.Telemetry().scene_committed == 0u));
    void* h = MemoryContext::HeapAlloc(512u, 64u);
    REQUIRE(h != nullptr);
    CHECK((reinterpret_cast<uptr>(h) % 64u) == 0u);
    MemoryContext::HeapFree(h);
}

} // namespace
