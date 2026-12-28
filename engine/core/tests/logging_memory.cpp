#include <engine/core/hardware_caps.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/memory/context.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/dynlib.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace core;
using namespace platform::os;

struct CapturedRecord {
    LogChannel channel;
    LogLevel level;
    Str channel_name;
    Str level_name;
    Str message;
    u64 sequence;
    u64 timestamp_ns;
    u32 line;
};

struct CaptureState {
    std::vector<CapturedRecord> records;
};

void CaptureSink(const LogRecord& rec, void* ud) {
    auto* state = static_cast<CaptureState*>(ud);
    state->records.push_back(CapturedRecord{
        rec.channel,
        rec.level,
        Str(rec.channel_name.View()),
        Str(rec.level_name.View()),
        Str(rec.message.View()),
        rec.sequence,
        rec.timestamp_ns,
        rec.line,
    });
}

struct ScopedLogReset {
    ~ScopedLogReset() {
        SetStructuredLogSink(nullptr, nullptr);
        ResetLogLevels();
    }
};

TEST_CASE("logging_memory: structured_channels_and_runtime_filtering") {
    ScopedLogReset guard;
    CaptureState cap;
    ResetLogLevels();
    SetStructuredLogSink(&CaptureSink, &cap);

    // Verify all 10 required channels exist with exact names and round-trip parsing.
    constexpr std::array<std::pair<LogChannel, StrView>, kLogChannelCount> kExpected = {{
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

    for (const auto& [ch, name] : kExpected) {
        CHECK(LogChannelName(ch).View() == name);
        const auto parsed = ParseLogChannel(name);
        REQUIRE(parsed.has_value());
        CHECK(*parsed == ch);
    }

    // Apply runtime filter spec: global=warn, hotreload=trace, battle=debug, audio=off.
    REQUIRE(ApplyLogFilter("warn, hotreload=trace; battle=debug, audio=off"));
    CHECK(GetLogLevel() == LogLevel::Warn);
    CHECK(EffectiveLogLevel(LogChannel::Engine) == LogLevel::Warn);
    CHECK(EffectiveLogLevel(LogChannel::HotReload) == LogLevel::Trace);
    CHECK(EffectiveLogLevel(LogChannel::Battle) == LogLevel::Debug);
    CHECK(EffectiveLogLevel(LogChannel::Audio) == LogLevel::Off);

    // Invalid spec must fail without altering existing levels.
    CHECK_FALSE(ApplyLogFilter("warn,not_a_channel=debug"));
    CHECK(EffectiveLogLevel(LogChannel::HotReload) == LogLevel::Trace);

    // Filtered-out messages must short-circuit argument evaluation.
    int side_effect = 0;
    auto make_msg = [&side_effect]() {
        ++side_effect;
        return Str("should_not_evaluate");
    };
    ENGINE_LOG_CH_INFO(LogChannel::Engine, make_msg());
    ENGINE_LOG_CH_ERROR(LogChannel::Audio, make_msg());
    CHECK(side_effect == 0);

    // Permitted messages across channels must emit structured records with monotonic sequences.
    ENGINE_LOG_CH_WARN(LogChannel::Engine, "engine_warn");
    ENGINE_LOG_CH_TRACE(LogChannel::HotReload, "reload_trace");
    ENGINE_LOG_CH_DEBUG(LogChannel::Battle, "battle_debug");
    ENGINE_LOG_CH_INFO(LogChannel::Field, "field_filtered");
    ENGINE_LOG_CH_ERROR(LogChannel::Scenario, "scenario_error");

    REQUIRE(cap.records.size() == 4u);
    CHECK(cap.records[0].channel == LogChannel::Engine);
    CHECK(cap.records[0].channel_name == "engine");
    CHECK(cap.records[0].level == LogLevel::Warn);
    CHECK(cap.records[0].message == "engine_warn");
    CHECK(cap.records[0].line > 0u);

    CHECK(cap.records[1].channel == LogChannel::HotReload);
    CHECK(cap.records[1].channel_name == "hotreload");
    CHECK(cap.records[1].level == LogLevel::Trace);
    CHECK(cap.records[1].sequence > cap.records[0].sequence);

    CHECK(cap.records[2].channel == LogChannel::Battle);
    CHECK(cap.records[2].level == LogLevel::Debug);
    CHECK(cap.records[2].sequence > cap.records[1].sequence);

    CHECK(cap.records[3].channel == LogChannel::Scenario);
    CHECK(cap.records[3].level == LogLevel::Error);
    CHECK(cap.records[3].sequence > cap.records[2].sequence);

    // Clearing a channel override restores inheritance from the global level.
    ClearChannelLogLevel(LogChannel::HotReload);
    CHECK_FALSE(GetChannelLogLevel(LogChannel::HotReload).has_value());
    CHECK(EffectiveLogLevel(LogChannel::HotReload) == LogLevel::Warn);
    CHECK_FALSE(ShouldLog(LogChannel::HotReload, LogLevel::Info));

    // Verify file sink flushes Warn/Error immediately and flushes buffered Info on CloseLogFile.
    SetStructuredLogSink(nullptr, nullptr);
    ResetLogLevels();
    const fixtures::TemporaryDirectory temporary;
    const auto log_path = temporary.Path() / "record.log";
    REQUIRE(SetLogFile(log_path.string()));
    ENGINE_LOG_CH_WARN(LogChannel::Engine, "immediate_warn_probe");
    {
        std::ifstream ifs(log_path);
        const Str contents((std::istreambuf_iterator<char>(ifs)), {});
        CHECK(contents.contains("[engine] immediate_warn_probe"));
    }
    ENGINE_LOG_CH_INFO(LogChannel::Engine, "file_sink_probe");
    CloseLogFile();
    {
        std::ifstream ifs(log_path);
        const Str contents((std::istreambuf_iterator<char>(ifs)), {});
        CHECK(contents.contains("[engine] immediate_warn_probe"));
        CHECK(contents.contains("[engine] file_sink_probe"));
    }
}

TEST_CASE("logging_memory: universal_hardware_capability_probing") {
    const CpuCapabilities cpu = ProbeCpuCapabilities();
    CHECK(cpu.logical_cores >= 1u);
    CHECK(cpu.cache_line_bytes >= 32u);
    CHECK(!CpuSimdLevelName(cpu.simd_level).empty());

    // Software rasterizer detection covers Linux Mesa, Windows WARP, Android SwiftShader, and Apple software.
    CHECK(IsSoftwareGpuDriverName("llvmpipe (LLVM 19.1.7, 256 bits)"));
    CHECK(IsSoftwareGpuDriverName("lavapipe"));
    CHECK(IsSoftwareGpuDriverName("Microsoft Basic Render Driver"));
    CHECK(IsSoftwareGpuDriverName("WARP"));
    CHECK(IsSoftwareGpuDriverName("SwiftShader"));
    CHECK_FALSE(IsSoftwareGpuDriverName("NVIDIA GeForce RTX 4090"));
    CHECK_FALSE(IsSoftwareGpuDriverName("AMD Radeon RX 7900 XTX"));
    CHECK_FALSE(IsSoftwareGpuDriverName("Apple M3 Pro"));
    CHECK_FALSE(IsSoftwareGpuDriverName(""));

    // Handheld APU detection covers Steam Deck (VanGogh/Aerith/0405) and Ryzen handhelds.
    CHECK(IsHandheldGpuAdapterName("AMD Radeon Graphics (RADV VANGOGH)"));
    CHECK(IsHandheldGpuAdapterName("AMD Custom GPU 0405"));
    CHECK(IsHandheldGpuAdapterName("AMD Radeon 780M Graphics"));
    CHECK(IsHandheldGpuAdapterName("AMD Ryzen Z1 Extreme"));
    CHECK_FALSE(IsHandheldGpuAdapterName("NVIDIA GeForce RTX 4090"));
    CHECK_FALSE(IsHandheldGpuAdapterName("AMD Radeon RX 7900 XTX"));
    CHECK_FALSE(IsHandheldGpuAdapterName(""));

    // Low-power iGPU detection excludes discrete RTX/GTX/RX/Arc cards.
    CHECK(IsLowPowerIgpuAdapterName("Intel(R) UHD Graphics 620"));
    CHECK(IsLowPowerIgpuAdapterName("Intel(R) Iris(R) Xe Graphics"));
    CHECK(IsLowPowerIgpuAdapterName("AMD Radeon 660M"));
    CHECK(IsLowPowerIgpuAdapterName("Mali-G78"));
    CHECK(IsLowPowerIgpuAdapterName("Adreno (TM) 740"));
    CHECK_FALSE(IsLowPowerIgpuAdapterName("NVIDIA GeForce RTX 4090"));
    CHECK_FALSE(IsLowPowerIgpuAdapterName("NVIDIA GeForce GTX 1080"));
    CHECK_FALSE(IsLowPowerIgpuAdapterName("AMD Radeon RX 7900 XTX"));
    CHECK_FALSE(IsLowPowerIgpuAdapterName("Intel(R) Arc(TM) A770 Graphics"));
    CHECK_FALSE(IsLowPowerIgpuAdapterName(""));

    RuntimeCapabilities rt{};
    rt.cpu = cpu;
    rt.gpu.driver_name = "vulkan";
    rt.gpu.adapter_name = "llvmpipe";
    rt.gpu.acceleration = GpuAcceleration::Software;
    rt.gpu.is_constrained = true;
    rt.audio.driver_name = "dummy";
    CHECK(rt.ShouldUseConstrainedGraphics());
    CHECK(rt.RecommendedWorkerThreads() >= 1u);
    CHECK(rt.RecommendedWorkerThreads() <= 16u);
    CHECK(rt.RecommendedCacheBudgetBytes() >= RuntimePerfConfig::kLowRamBudgetBytes);
    const Str summary = rt.FormatSummary();
    CHECK(summary.contains("host_caps "));
    CHECK(summary.contains("gpu_accel=software"));
    CHECK(summary.contains("constrained=1"));
}

TEST_CASE("logging_memory: cross_platform_module_naming") {
    CHECK(SharedLibExtension(ModulePlatform::Windows) == ".dll");
    CHECK(SharedLibExtension(ModulePlatform::Linux) == ".so");
    CHECK(SharedLibExtension(ModulePlatform::MacOS) == ".dylib");

    CHECK(SharedLibPrefix(ModulePlatform::Windows) == "");
    CHECK(SharedLibPrefix(ModulePlatform::Linux) == "lib");
    CHECK(SharedLibPrefix(ModulePlatform::MacOS) == "lib");

    CHECK(FormatModuleFilename("game", ModulePlatform::Windows) == "game.dll");
    CHECK(FormatModuleFilename("game.so", ModulePlatform::Windows) == "game.dll");
    CHECK(FormatModuleFilename("game.DlL", ModulePlatform::Windows) == "game.dll");
    CHECK(FormatModuleFilename("game", ModulePlatform::Linux, false) == "game.so");
    CHECK(FormatModuleFilename("game", ModulePlatform::Linux, true) == "libgame.so");
    CHECK(FormatModuleFilename("game", ModulePlatform::MacOS, false) == "game.dylib");
    CHECK(FormatModuleFilename("game", ModulePlatform::MacOS, true) == "libgame.dylib");

    const auto win_cands = CandidateModulePaths("game", ModulePlatform::Windows);
    REQUIRE(win_cands.size() >= 2u);
    CHECK(win_cands[0] == "game.dll");
    CHECK(win_cands[1] == "libgame.dll");

    const auto lin_cands = CandidateModulePaths("modules/game", ModulePlatform::Linux);
    REQUIRE(lin_cands.size() >= 2u);
    CHECK(lin_cands[0].ends_with("game.so"));
    CHECK(lin_cands[1].ends_with("libgame.so"));

    const auto mac_cands = CandidateModulePaths("modules/game", ModulePlatform::MacOS);
    REQUIRE(mac_cands.size() >= 2u);
    CHECK(mac_cands[0].ends_with("game.dylib"));
    CHECK(mac_cands[1].ends_with("libgame.dylib"));

    using core::PathFromUtf8;
    using core::PathToUtf8;

    CHECK(FormatModuleFilename("caf\xc3\xa9", ModulePlatform::Windows) == "caf\xc3\xa9.dll");
    CHECK(FormatModuleFilename("caf\xc3\xa9.DLL", ModulePlatform::Windows) == "caf\xc3\xa9.dll");

    const auto source = CreatePrivateTempDir("engine_modname_");
    const auto shadows = CreatePrivateTempDir("engine_modname_");
    REQUIRE(source.has_value());
    REQUIRE(shadows.has_value());
    REQUIRE(*source != *shadows);
    const auto dir = PathFromUtf8(*source) / std::filesystem::path(u8"東京 module");
    REQUIRE(std::filesystem::create_directory(dir));
    const auto stem = dir / std::filesystem::path(u8"café");
    auto prefixed = dir / std::filesystem::path(u8"libcafé");
    prefixed += SharedLibExtension();
    {
        std::ofstream out(prefixed, std::ios::binary);
        out << "module";
        out.close();
        REQUIRE(out.good());
    }

    const auto resolved = ResolveModulePath(PathToUtf8(stem));
    REQUIRE(resolved == PathToUtf8(prefixed));
    CHECK(ResolveModulePath(resolved + '\0' + "ignored").empty());
    i64 stamp = 0;
    CHECK(QueryLibraryMtime(resolved, stamp));
    const auto copy = CopyLibraryToShadowDir(resolved, *shadows, 1, 1);
    REQUIRE(!copy.empty());
    CHECK(std::filesystem::file_size(PathFromUtf8(copy)) == 6u);
    RemoveLibraryFile(copy);
    CHECK_FALSE(QueryLibraryMtime(copy, stamp));

    auto direct = stem;
    direct += SharedLibExtension();
    REQUIRE(std::filesystem::copy_file(prefixed, direct));
    CHECK(ResolveModulePath(PathToUtf8(stem)) == PathToUtf8(direct));
    CHECK(ResolveModulePath(resolved) == resolved);
    RemovePrivateTempDir(*shadows);
    RemovePrivateTempDir(*source);
    CHECK_FALSE(std::filesystem::exists(dir));
}

TEST_CASE("logging_memory: five_tier_memory_context_frame_scratch_and_scene_reset") {
    MemoryContextConfig cfg{};
    cfg.frame_reserve_bytes = usize{2} * 1024 * 1024;
    cfg.scene_reserve_bytes = usize{4} * 1024 * 1024;
    cfg.commit_granularity = usize{64} * 1024;

    MemoryContext mem(cfg);

    // Tier-2 scratch guard with conflict avoidance
    {
        ScratchGuard s1 = MemoryContext::Scratch();
        auto* p1 = s1.Arena().Alloc<u64>(8);
        REQUIRE(p1 != nullptr);
        p1[0] = 0x12345678ULL;
        const std::array<const VirtualArena*, 1> conflicts{&s1.Arena()};
        ScratchGuard s2 = MemoryContext::Scratch(conflicts);
        CHECK(&s1.Arena() != &s2.Arena());
        auto* p2 = s2.Arena().Alloc<u64>(8);
        REQUIRE(p2 != nullptr);
        p2[0] = 0x87654321ULL;
        CHECK(p1[0] == 0x12345678ULL);
    }

    // Tier-3 ping-pong FrameArena
    auto* f0 = mem.FrameAllocTyped<u32>(32);
    REQUIRE(f0 != nullptr);
    f0[0] = 77u;
    CHECK(mem.Telemetry().frame_used > 0u);

    mem.BeginFrame();
    const MemoryTelemetry t1 = mem.Telemetry();
    CHECK(t1.frame_index == 1u);
    CHECK(t1.frame_used == 0u);
    CHECK(t1.previous_frame_used > 0u);

    // Tier-4a Scene/AreaArena reset + decommit
    auto* s_buf = mem.SceneAllocTyped<u64>(128);
    REQUIRE(s_buf != nullptr);
    s_buf[0] = 0xABCDEFULL;
    CHECK(mem.Telemetry().scene_used > 0u);
    CHECK(mem.Telemetry().scene_committed >= cfg.commit_granularity);

    mem.ResetScene(true);
    const MemoryTelemetry t2 = mem.Telemetry();
    CHECK(t2.scene_generation == 1u);
    CHECK(t2.scene_used == 0u);
    CHECK(t2.scene_committed == 0u);

    // Aligned heap boundary
    void* h = MemoryContext::HeapAlloc(512u, 64u);
    REQUIRE(h != nullptr);
    CHECK((reinterpret_cast<uptr>(h) % 64u) == 0u);
    MemoryContext::HeapFree(h);
}

TEST_CASE("logging_memory: create_private_temp_dir_rejects_traversal_prefixes") {
    CHECK_FALSE(CreatePrivateTempDir("../escape_").has_value());
    CHECK_FALSE(CreatePrivateTempDir("/tmp/abs_").has_value());
    CHECK_FALSE(CreatePrivateTempDir("sub/dir_").has_value());
    CHECK_FALSE(CreatePrivateTempDir("..").has_value());
    CHECK_FALSE(CreatePrivateTempDir("foo..bar_").has_value());
    CHECK_FALSE(CreatePrivateTempDir(".").has_value());
    CHECK_FALSE(CreatePrivateTempDir(StrView("bad\0prefix", 10)).has_value());
#if defined(_WIN32)
    CHECK_FALSE(CreatePrivateTempDir("sub\\dir_").has_value());
    CHECK_FALSE(CreatePrivateTempDir("C:drive_").has_value());
#endif

    const auto ok = CreatePrivateTempDir("engine_safe_tmp_");
    REQUIRE(ok.has_value());
    CHECK(std::filesystem::is_directory(core::PathFromUtf8(*ok)));
    RemovePrivateTempDir(*ok);
}
} // namespace
