#include <engine/core/random/rng.hpp>
#include <engine/sim/game_host.hpp>

#include "test_module_shared.hpp"

#include <chrono>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

using namespace sim;
using namespace core;
using namespace test_contract;

struct LogCapture {
    ~LogCapture() {
        SetStructuredLogSink(nullptr, nullptr);
        ResetLogLevels();
    }

    std::vector<std::pair<LogChannel, Str>> entries;
};

void CaptureModLogs(const LogRecord& rec, void* ud) {
    auto* cap = static_cast<LogCapture*>(ud);
    cap->entries.emplace_back(rec.channel, Str(rec.message.View()));
}

TEST_CASE("module_hot_reload: flat_c_abi_state_handover_pod_events_and_rollback") {
    LogCapture logs;
    ResetLogLevels();
    SetStructuredLogSink(&CaptureModLogs, &logs);

    SimRuntime world;
    RNGHub rng{0x12345678ULL};
    GameHost host{world, nullptr, nullptr, nullptr, &rng};

    std::vector<u64> generations;
    auto loaded = world.EventsBus().Subscribe<GameModuleLoadedEvent>([&](const auto& event) {
        generations.push_back(event.generation);
        CHECK(host.ReloadGeneration() == event.generation);
        CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
        host.Unload();
        CHECK(host.IsLoaded());
    });
    std::vector<PongPod> pongs;
    StatsReportPod last_report{};
    auto sub_pod = world.EventsBus().Subscribe<PodBoundaryEvent>([&](const PodBoundaryEvent& ev) {
        if (ev.type_id == kEventPongId && ev.payload.size() == sizeof(PongPod)) {
            PongPod p{};
            std::memcpy(&p, ev.payload.data(), sizeof(p));
            pongs.push_back(p);
        } else if (ev.type_id == kEventStatsReportId && ev.payload.size() == sizeof(StatsReportPod)) {
            std::memcpy(&last_report, ev.payload.data(), sizeof(last_report));
        }
    });

    // 1. Reject bad-ABI shared module cleanly
    CHECK_FALSE(host.LoadDynamic(TEST_MODULE_BAD_ABI_PATH));
    CHECK_FALSE(host.IsLoaded());

    // 2. Load rev1 via cross-platform stem resolution (no .so/.dll/.dylib extension!)
    const std::filesystem::path rev1_path{TEST_MODULE_V1_PATH};
    const Str rev1_stem = (rev1_path.parent_path() / rev1_path.stem()).string();
    REQUIRE(host.LoadDynamic(rev1_stem));
    REQUIRE(host.IsLoaded());
    REQUIRE(host.IsModuleContract());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == 1u);
    const Str rev1_shadow = host.ShadowPath();
    REQUIRE(GameHost::IsLibraryMapped(rev1_shadow));

    // Tick rev1 3 times: hp += 6 (56 + i), score = 100 + 15 = 115, ticks = 3
    for (int t = 0; t < 3; ++t) {
        world.BeginFrame(1.0 / 60.0);
        host.Tick(1.0 / 60.0);
        world.EndFrame();
    }

    // Flat C POD Ping -> module-local handler -> Flat C POD Pong (+20 -> score = 135)
    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{2}));
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 1u);
    CHECK(pongs.back().module_rev == 1u);
    CHECK(pongs.back().score == 135);
    CHECK(pongs.back().ticks == 3u);

    // 3. Failed reload onto bad-ABI module MUST roll back cleanly to rev1 with versioned state restored!
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_BAD_ABI_PATH));
    REQUIRE(host.IsLoaded());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == 1u);

    CHECK(generations == std::vector<u64>{1, 1});
    // Rolled-back rev1 still handles POD events with preserved score=135 & ticks=3 (+10 -> score=145)
    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{1}));
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 2u);
    CHECK(pongs.back().module_rev == 1u);
    CHECK(pongs.back().score == 145);
    CHECK(pongs.back().ticks == 3u);

    // 4. Live shadow-copy hot-reload rev1 -> rev2 with versioned binary snapshot handover (schema 1 -> 2)
    //    Migrates all 64 unit records across module-private state with zero internal types crossing the DLL.
    const Str pre_v2_shadow = host.ShadowPath();
    REQUIRE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    CHECK_FALSE(GameHost::IsLibraryMapped(pre_v2_shadow));
    CHECK(GameHost::IsLibraryMapped(host.ShadowPath()));
    CHECK(host.ActiveGameId() == "contract.module.rev2");
    CHECK(host.ReloadGeneration() == 2u);
    CHECK(generations == std::vector<u64>{1, 1, 2});

    // Tick rev2 twice: combo += 10, ticks 3 -> 5, score = 145 + 2*(10*3) = 205
    host.Tick(1.0 / 60.0);
    host.Tick(1.0 / 60.0);

    // Flat C POD Ping on rev2: +1 * 100 * 3 = +300 -> score = 505
    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{1}));
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 3u);
    CHECK(pongs.back().module_rev == 2u);
    CHECK(pongs.back().score == 505);
    CHECK(pongs.back().ticks == 5u);
    CHECK(pongs.back().multiplier == 3);

    // Query migrated entity stats strictly through flat C POD event bridge
    REQUIRE(host.TriggerPodEvent(kEventQueryStatsId, QueryStatsPod{}));
    CHECK(last_report.entity_count == kUnitCount);
    CHECK(last_report.first_hp == 56);
    CHECK(last_report.first_sp == 20);
    CHECK(last_report.first_combo == 10);
    CHECK(last_report.last_hp == 56 + static_cast<i64>(kUnitCount - 1u));
    CHECK(last_report.last_sp == 20 + static_cast<i64>(kUnitCount - 1u));
    CHECK(last_report.last_combo == 10);

    // Verify structured logs arrived from inside both dynamic modules & engine hotreload channel
    bool saw_game_log = false;
    bool saw_battle_log = false;
    bool saw_hotreload_log = false;
    for (const auto& [ch, msg] : logs.entries) {
        if (ch == LogChannel::Game && msg.contains("test_module_v1")) saw_game_log = true;
        if (ch == LogChannel::Battle && msg.contains("test_module_v2")) saw_battle_log = true;
        if (ch == LogChannel::HotReload && msg.contains("migrated module state")) saw_hotreload_log = true;
    }
    CHECK(saw_game_log);
    CHECK(saw_battle_log);
    CHECK(saw_hotreload_log);

    const Str rev2_shadow = host.ShadowPath();
    host.Unload();
    CHECK_FALSE(host.IsLoaded());
    CHECK_FALSE(GameHost::IsLibraryMapped(rev2_shadow));
}

TEST_CASE("module_hot_reload: same_path_rollback_and_invalid_module_recovery") {
    auto tmp_dir = platform::os::CreatePrivateTempDir("engine_module_reload_");
    REQUIRE(tmp_dir.has_value());
    const std::filesystem::path dir{*tmp_dir};
    struct DirCleanup {
        std::filesystem::path path;
        ~DirCleanup() {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    } cleanup{dir};

    const std::filesystem::path live_path = dir / "live_game_module.so";
    std::error_code ec;
    std::filesystem::copy_file(TEST_MODULE_V1_PATH, live_path, std::filesystem::copy_options::overwrite_existing, ec);
    REQUIRE(!ec);

    SimRuntime world;
    GameHost host{world};
    REQUIRE(host.LoadDynamic(live_path.string()));
    REQUIRE(host.IsLoaded());
    REQUIRE(host.IsModuleContract());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    const u64 gen = host.ReloadGeneration();
    const Str rev1_shadow = host.ShadowPath();
    REQUIRE(GameHost::IsLibraryMapped(rev1_shadow));

    // 3 ticks: score = 100 + 15 = 115, ticks = 3, first hp = 56.
    for (int t = 0; t < 3; ++t) {
        world.BeginFrame(1.0 / 60.0);
        host.Tick(1.0 / 60.0);
        world.EndFrame();
    }

    std::vector<PongPod> pongs;
    auto sub_pod = world.EventsBus().Subscribe<PodBoundaryEvent>([&](const PodBoundaryEvent& ev) {
        if (ev.type_id == kEventPongId && ev.payload.size() == sizeof(PongPod)) {
            PongPod p{};
            std::memcpy(&p, ev.payload.data(), sizeof(p));
            pongs.push_back(p);
        }
    });

    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{2}));
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 1u);
    CHECK(pongs.back().score == 135);
    CHECK(pongs.back().ticks == 3u);

    // Same-path overwrite with a bad-ABI module; poll_hot_reload must fail and roll back atomically.
    std::filesystem::copy_file(TEST_MODULE_BAD_ABI_PATH, live_path, std::filesystem::copy_options::overwrite_existing,
                               ec);
    REQUIRE(!ec);
    const auto stamp = std::filesystem::last_write_time(live_path, ec);
    REQUIRE(!ec);
    std::filesystem::last_write_time(live_path, stamp + std::chrono::seconds(5), ec);
    REQUIRE(!ec);

    CHECK_FALSE(host.PollHotReload());
    REQUIRE(host.IsLoaded());
    CHECK(host.IsModuleContract());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == gen);
    CHECK(host.ShadowPath() == rev1_shadow);
    REQUIRE(GameHost::IsLibraryMapped(rev1_shadow));

    // State handover survived the rollback: score = 135 + 1*10 = 145, ticks remains 3.
    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{1}));
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 2u);
    CHECK(pongs.back().module_rev == 1u);
    CHECK(pongs.back().score == 145);
    CHECK(pongs.back().ticks == 3u);

    // Non-ELF bytes at the same path are rejected and rolled back.
    {
        std::ofstream out(live_path, std::ios::binary | std::ios::trunc);
        out << "definitely not a shared object";
    }
    CHECK_FALSE(host.ReloadDynamic(live_path.string()));
    REQUIRE(host.IsLoaded());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == gen);
    REQUIRE(GameHost::IsLibraryMapped(host.ShadowPath()));

    // Truncated ELF bytes at the same path are rejected and rolled back too.
    std::vector<char> truncated(256);
    {
        std::ifstream in(TEST_MODULE_V1_PATH, std::ios::binary);
        in.read(truncated.data(), static_cast<std::streamsize>(truncated.size()));
        truncated.resize(static_cast<usize>(in.gcount()));
    }
    {
        std::ofstream out(live_path, std::ios::binary | std::ios::trunc);
        out.write(truncated.data(), static_cast<std::streamsize>(truncated.size()));
    }
    CHECK_FALSE(host.ReloadDynamic(live_path.string()));
    REQUIRE(host.IsLoaded());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == gen);

    // State still preserved after both invalid-candidate failures (score 145 + 10 = 155, ticks 3).
    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{1}));
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 3u);
    CHECK(pongs.back().score == 155);
    CHECK(pongs.back().ticks == 3u);

    // Same-path recovery: valid rev2 replaces the file and migrates state, retiring rev1's shadow.
    std::filesystem::copy_file(TEST_MODULE_V2_PATH, live_path, std::filesystem::copy_options::overwrite_existing, ec);
    REQUIRE(!ec);
    const auto reload_start = std::chrono::steady_clock::now();
    REQUIRE(host.ReloadDynamic(live_path.string()));
    const f64 reload_ms =
        std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - reload_start).count();
    CHECK_MESSAGE(reload_ms < 50.0, "F5 hot-reload exceeded 50 ms budget: " << reload_ms << " ms");
    CHECK(host.ActiveGameId() == "contract.module.rev2");
    CHECK(host.ReloadGeneration() == gen + 1u);
    CHECK_FALSE(GameHost::IsLibraryMapped(rev1_shadow));
    const Str rev2_shadow = host.ShadowPath();
    REQUIRE(GameHost::IsLibraryMapped(rev2_shadow));

    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{1}));
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 4u);
    CHECK(pongs.back().module_rev == 2u);
    CHECK(pongs.back().score == 455);
    CHECK(pongs.back().ticks == 3u);
    CHECK(pongs.back().multiplier == 3);

    host.Unload();
    CHECK_FALSE(host.IsLoaded());
    CHECK_FALSE(GameHost::IsLibraryMapped(rev2_shadow));
}

TEST_CASE("module_hot_reload: direct_load_skips_shadow_copy_until_reload") {
    SimRuntime world;
    GameHost host{world};

    REQUIRE(host.LoadDynamic(TEST_MODULE_V1_PATH, nullptr, false));
    REQUIRE(host.IsLoaded());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ShadowPath().empty());
    CHECK(host.ShadowDir().empty());
    CHECK(GameHost::IsLibraryMapped(TEST_MODULE_V1_PATH));

    host.Tick(1.0 / 60.0);

    // Failed reload rolls back to the untouched source path without deleting it.
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_BAD_ABI_PATH));
    REQUIRE(host.IsLoaded());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ShadowPath().empty());
    CHECK(std::filesystem::exists(TEST_MODULE_V1_PATH));

    // Successful reload switches to a shadow copy.
    REQUIRE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    CHECK(host.ActiveGameId() == "contract.module.rev2");
    REQUIRE_FALSE(host.ShadowPath().empty());
    CHECK(GameHost::IsLibraryMapped(host.ShadowPath()));
    CHECK_FALSE(GameHost::IsLibraryMapped(TEST_MODULE_V1_PATH));

    const Str rev2_shadow = host.ShadowPath();
    host.Unload();
    CHECK_FALSE(host.IsLoaded());
    CHECK_FALSE(GameHost::IsLibraryMapped(rev2_shadow));
}

TEST_CASE("module_hot_reload: capture_failure_candidate_restore_isolation_and_still_mapped_dso") {
    SimRuntime world;
    GameHost host{world};
    auto& bridge = world.Bridge();
    bridge.width = 1280u;
    bridge.height = 720u;

    std::vector<PongPod> pongs;
    u32 unload_events = 0u;
    auto sub_pod = world.EventsBus().Subscribe<PodBoundaryEvent>([&](const PodBoundaryEvent& ev) {
        if (ev.type_id == kEventPongId && ev.payload.size() == sizeof(PongPod)) {
            PongPod p{};
            std::memcpy(&p, ev.payload.data(), sizeof(p));
            pongs.push_back(p);
        }
    });
    auto sub_unload = world.EventsBus().Subscribe<GameModuleUnloadingEvent>(
        [&](const GameModuleUnloadingEvent&) { ++unload_events; });

    REQUIRE(host.LoadDynamic(TEST_MODULE_V1_PATH));
    host.Tick(1.0 / 60.0);
    host.Tick(1.0 / 60.0); // ticks = 2, score = 110

    // Seed live bridge state to verify failed staging candidate never mutates live bridge.
    bridge.frame.active_mode = "LIVE_MODE";
    bridge.frame.status_banner = "LIVE_BANNER";
    bridge.frame.camera.active = true;
    bridge.frame.camera.cut_epoch = 12u;
    bridge.frame.camera.target = Vec3{1.0f, 2.0f, 3.0f};
    bridge.frame.textures.clear();
    bridge.frame.audio_commands.clear();
    bridge.frame.ui_commands.show_screens.clear();

    // 1. State capture failure MUST abort reload before unloading old module, preserving live instance!
    REQUIRE(host.TriggerPodEvent(kEventFailNextSerializeId, QueryStatsPod{}));
    const u32 unloads_before = unload_events;
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    CHECK(unload_events == unloads_before);
    REQUIRE(host.IsLoaded());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == 1u);
    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{1})); // score 110 + 10 = 120
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 1u);
    CHECK(pongs.back().module_rev == 1u);
    CHECK(pongs.back().score == 120);
    CHECK(pongs.back().ticks == 2u);

    // 2. Candidate restore failure: failing candidate attempts render/audio/UI/HUD writes during staging.
    //    Live bridge MUST remain completely untouched and old module rolls back cleanly with state intact!
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_V2_PATH, kFailingRestoreEntrySymbol));
    REQUIRE(host.IsLoaded());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == 1u);
    CHECK(bridge.frame.active_mode == "LIVE_MODE");
    CHECK(bridge.frame.status_banner == "LIVE_BANNER");
    CHECK(bridge.frame.camera.cut_epoch == 12u);
    CHECK(bridge.frame.camera.target.x == doctest::Approx(1.0f));
    CHECK(bridge.frame.textures.empty());
    CHECK(bridge.frame.audio_commands.empty());
    CHECK(bridge.frame.ui_commands.show_screens.empty());

    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{1})); // score 120 + 10 = 130
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 2u);
    CHECK(pongs.back().module_rev == 1u);
    CHECK(pongs.back().score == 130);
    CHECK(pongs.back().ticks == 2u);

    // 3. Still-mapped DSO: pinning the old shadow library prevents unmap; reload MUST be rejected cleanly
    //    without loading v2 while recovering the old module and its captured state.
    const Str pinned_shadow = host.ShadowPath();
    REQUIRE_FALSE(pinned_shadow.empty());
    platform::os::DynLib external_pin;
    REQUIRE(external_pin.Open(pinned_shadow));
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    REQUIRE(host.IsLoaded());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == 1u);
    REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{1})); // score 130 + 10 = 140
    world.EventsBus().Flush();
    REQUIRE(pongs.size() == 3u);
    CHECK(pongs.back().module_rev == 1u);
    CHECK(pongs.back().score == 140);

    // Once external pin releases, reload to rev2 succeeds cleanly and migrates state.
    external_pin.Close();
    REQUIRE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    CHECK(host.ActiveGameId() == "contract.module.rev2");
    CHECK(host.ReloadGeneration() == 2u);
    CHECK_FALSE(GameHost::IsLibraryMapped(pinned_shadow));

    host.Unload();
}

} // namespace
