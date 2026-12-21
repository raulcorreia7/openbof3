#include <engine/core/dynlib.hpp>
#include <engine/core/log.hpp>
#include <engine/core/memory_context.hpp>
#include <foundation/paths/utf8.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace engine::core;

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

void capture_sink(const LogRecord& rec, void* ud) {
    auto* state = static_cast<CaptureState*>(ud);
    state->records.push_back(CapturedRecord{
        rec.channel,
        rec.level,
        Str(rec.channel_name.view()),
        Str(rec.level_name.view()),
        Str(rec.message.view()),
        rec.sequence,
        rec.timestamp_ns,
        rec.line,
    });
}

struct ScopedLogReset {
    ~ScopedLogReset() {
        set_structured_log_sink(nullptr, nullptr);
        set_log_sink(nullptr);
        reset_log_levels();
    }
};

TEST_CASE("logging_memory: structured_channels_and_runtime_filtering") {
    ScopedLogReset guard;
    CaptureState cap;
    reset_log_levels();
    set_structured_log_sink(&capture_sink, &cap);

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
        CHECK(log_channel_name(ch).view() == name);
        const auto parsed = parse_log_channel(name);
        REQUIRE(parsed.has_value());
        CHECK(*parsed == ch);
    }

    // Apply runtime filter spec: global=warn, hotreload=trace, battle=debug, audio=off.
    REQUIRE(apply_log_filter("warn, hotreload=trace; battle=debug, audio=off"));
    CHECK(get_log_level() == LogLevel::Warn);
    CHECK(effective_log_level(LogChannel::Engine) == LogLevel::Warn);
    CHECK(effective_log_level(LogChannel::HotReload) == LogLevel::Trace);
    CHECK(effective_log_level(LogChannel::Battle) == LogLevel::Debug);
    CHECK(effective_log_level(LogChannel::Audio) == LogLevel::Off);

    // Invalid spec must fail without altering existing levels.
    CHECK_FALSE(apply_log_filter("warn,not_a_channel=debug"));
    CHECK(effective_log_level(LogChannel::HotReload) == LogLevel::Trace);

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
    clear_channel_log_level(LogChannel::HotReload);
    CHECK_FALSE(get_channel_log_level(LogChannel::HotReload).has_value());
    CHECK(effective_log_level(LogChannel::HotReload) == LogLevel::Warn);
    CHECK_FALSE(should_log(LogChannel::HotReload, LogLevel::Info));

    // Verify spdlog file sink writes structured records and closes cleanly.
    set_structured_log_sink(nullptr, nullptr);
    reset_log_levels();
    const fixtures::TemporaryDirectory temporary;
    const auto log_path = temporary.path() / "record.log";
    REQUIRE(set_log_file(log_path.string()));
    ENGINE_LOG_CH_INFO(LogChannel::Engine, "spdlog_file_probe");
    close_log_file();
    {
        std::ifstream ifs(log_path);
        const Str contents((std::istreambuf_iterator<char>(ifs)), {});
        CHECK(contents.contains("[engine] spdlog_file_probe"));
    }
}

TEST_CASE("logging_memory: cross_platform_module_naming") {
    CHECK(shared_lib_extension(ModulePlatform::Windows) == ".dll");
    CHECK(shared_lib_extension(ModulePlatform::Linux) == ".so");
    CHECK(shared_lib_extension(ModulePlatform::MacOS) == ".dylib");

    CHECK(shared_lib_prefix(ModulePlatform::Windows) == "");
    CHECK(shared_lib_prefix(ModulePlatform::Linux) == "lib");
    CHECK(shared_lib_prefix(ModulePlatform::MacOS) == "lib");

    CHECK(format_module_filename("game", ModulePlatform::Windows) == "game.dll");
    CHECK(format_module_filename("game.so", ModulePlatform::Windows) == "game.dll");
    CHECK(format_module_filename("game.DlL", ModulePlatform::Windows) == "game.dll");
    CHECK(format_module_filename("game", ModulePlatform::Linux, false) == "game.so");
    CHECK(format_module_filename("game", ModulePlatform::Linux, true) == "libgame.so");
    CHECK(format_module_filename("game", ModulePlatform::MacOS, false) == "game.dylib");
    CHECK(format_module_filename("game", ModulePlatform::MacOS, true) == "libgame.dylib");

    const auto win_cands = candidate_module_paths("game", ModulePlatform::Windows);
    REQUIRE(win_cands.size() >= 2u);
    CHECK(win_cands[0] == "game.dll");
    CHECK(win_cands[1] == "libgame.dll");

    const auto lin_cands = candidate_module_paths("modules/game", ModulePlatform::Linux);
    REQUIRE(lin_cands.size() >= 2u);
    CHECK(lin_cands[0].ends_with("game.so"));
    CHECK(lin_cands[1].ends_with("libgame.so"));

    const auto mac_cands = candidate_module_paths("modules/game", ModulePlatform::MacOS);
    REQUIRE(mac_cands.size() >= 2u);
    CHECK(mac_cands[0].ends_with("game.dylib"));
    CHECK(mac_cands[1].ends_with("libgame.dylib"));

    using foundation::paths::path_from_utf8;
    using foundation::paths::path_to_utf8;

    CHECK(format_module_filename("caf\xc3\xa9", ModulePlatform::Windows) == "caf\xc3\xa9.dll");
    CHECK(format_module_filename("caf\xc3\xa9.DLL", ModulePlatform::Windows) == "caf\xc3\xa9.dll");

    const auto source = create_private_temp_dir("engine_modname_");
    const auto shadows = create_private_temp_dir("engine_modname_");
    REQUIRE(source.has_value());
    REQUIRE(shadows.has_value());
    REQUIRE(*source != *shadows);
    const auto dir = path_from_utf8(*source) / std::filesystem::path(u8"東京 module");
    REQUIRE(std::filesystem::create_directory(dir));
    const auto stem = dir / std::filesystem::path(u8"café");
    auto prefixed = dir / std::filesystem::path(u8"libcafé");
    prefixed += shared_lib_extension();
    {
        std::ofstream out(prefixed, std::ios::binary);
        out << "module";
        out.close();
        REQUIRE(out.good());
    }

    const auto resolved = resolve_module_path(path_to_utf8(stem));
    REQUIRE(resolved == path_to_utf8(prefixed));
    CHECK(resolve_module_path(resolved + '\0' + "ignored").empty());
    i64 stamp = 0;
    CHECK(query_library_mtime(resolved, stamp));
    const auto copy = copy_library_to_shadow_dir(resolved, *shadows, 1, 1);
    REQUIRE(!copy.empty());
    CHECK(std::filesystem::file_size(path_from_utf8(copy)) == 6u);
    remove_library_file(copy);
    CHECK_FALSE(query_library_mtime(copy, stamp));

    auto direct = stem;
    direct += shared_lib_extension();
    REQUIRE(std::filesystem::copy_file(prefixed, direct));
    CHECK(resolve_module_path(path_to_utf8(stem)) == path_to_utf8(direct));
    CHECK(resolve_module_path(resolved) == resolved);
    remove_private_temp_dir(*shadows);
    remove_private_temp_dir(*source);
    CHECK_FALSE(std::filesystem::exists(dir));
}

TEST_CASE("logging_memory: five_tier_memory_context_frame_scratch_and_scene_reset") {
    MemoryContextConfig cfg{};
    cfg.frame_reserve_bytes = usize{2} * 1024 * 1024;
    cfg.scene_reserve_bytes = usize{4} * 1024 * 1024;
    cfg.commit_granularity = usize{64} * 1024;
    cfg.tlsf_capacity_bytes = usize{512} * 1024 + 1;

    MemoryContext mem(cfg);

    // Tier-2 scratch guard with conflict avoidance
    {
        ScratchGuard s1 = MemoryContext::scratch();
        auto* p1 = s1.arena().alloc<u64>(8);
        REQUIRE(p1 != nullptr);
        p1[0] = 0x12345678ULL;
        const std::array<const VirtualArena*, 1> conflicts{&s1.arena()};
        ScratchGuard s2 = MemoryContext::scratch(conflicts);
        CHECK(&s1.arena() != &s2.arena());
        auto* p2 = s2.arena().alloc<u64>(8);
        REQUIRE(p2 != nullptr);
        p2[0] = 0x87654321ULL;
        CHECK(p1[0] == 0x12345678ULL);
    }

    // Tier-3 ping-pong FrameArena
    auto* f0 = mem.frame_alloc_typed<u32>(32);
    REQUIRE(f0 != nullptr);
    f0[0] = 77u;
    CHECK(mem.telemetry().frame_used > 0u);

    mem.begin_frame();
    const MemoryTelemetry t1 = mem.telemetry();
    CHECK(t1.frame_index == 1u);
    CHECK(t1.frame_used == 0u);
    CHECK(t1.previous_frame_used > 0u);

    // Tier-4a Scene/AreaArena reset + decommit
    auto* s_buf = mem.scene_alloc_typed<u64>(128);
    REQUIRE(s_buf != nullptr);
    s_buf[0] = 0xABCDEFULL;
    CHECK(mem.telemetry().scene_used > 0u);
    CHECK(mem.telemetry().scene_committed >= cfg.commit_granularity);

    mem.reset_scene(true);
    const MemoryTelemetry t2 = mem.telemetry();
    CHECK(t2.scene_generation == 1u);
    CHECK(t2.scene_used == 0u);
    CHECK(t2.scene_committed == 0u);

    // Pool telemetry is stable across first use and includes minimum size and alignment.
    CHECK(t2.tlsf_capacity == TlsfPool(cfg.tlsf_capacity_bytes).capacity_bytes());
    CHECK(t2.tlsf_used == 0u);
    CHECK(t2.tlsf_live_blocks == 0u);
    mem.tlsf_free(nullptr);

    void* blk = mem.tlsf_alloc(4096u, 64u);
    REQUIRE(blk != nullptr);
    CHECK((reinterpret_cast<uptr>(blk) % 64u) == 0u);
    std::memset(blk, 0x5A, 4096u);
    CHECK(mem.tlsf_pool().capacity_bytes() == t2.tlsf_capacity);
    CHECK(mem.telemetry().tlsf_live_blocks == 1u);
    CHECK(mem.telemetry().tlsf_used >= 4096u);
    mem.tlsf_free(blk);
    CHECK(mem.telemetry().tlsf_live_blocks == 0u);
    CHECK(mem.telemetry().tlsf_used == 0u);

    // Tier-5 aligned heap boundary
    void* h = MemoryContext::heap_alloc(512u, 64u);
    REQUIRE(h != nullptr);
    CHECK((reinterpret_cast<uptr>(h) % 64u) == 0u);
    MemoryContext::heap_free(h);
}
} // namespace
