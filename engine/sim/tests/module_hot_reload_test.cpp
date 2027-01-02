#include <engine/core/random/rng.hpp>
#include <engine/sim/game_host.hpp>

#include "test_module_shared.hpp"

#include <chrono>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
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
    static_cast<LogCapture*>(ud)->entries.emplace_back(rec.channel, Str(rec.message.View()));
}

struct PodWatcher {
    SimRuntime& world;
    GameHost& host;
    std::vector<PongPod> pongs;
    StatsReportPod last_report{};
    EventSubscription sub;

    PodWatcher(SimRuntime& w, GameHost& h)
        : world(w), host(h), sub(w.EventsBus().Subscribe<PodBoundaryEvent>([this](const PodBoundaryEvent& ev) {
              if (ev.type_id == kEventPongId && ev.payload.size() == sizeof(PongPod)) {
                  PongPod p{};
                  std::memcpy(&p, ev.payload.data(), sizeof(p));
                  pongs.push_back(p);
              } else if (ev.type_id == kEventStatsReportId && ev.payload.size() == sizeof(StatsReportPod)) {
                  std::memcpy(&last_report, ev.payload.data(), sizeof(last_report));
              }
          })) {}

    void TickFrames(int n) {
        for (int t = 0; t < n; ++t) {
            world.BeginFrame(1.0 / 60.0);
            host.Tick(1.0 / 60.0);
            world.EndFrame();
        }
    }

    void ExpectPing(i32 amount, u32 rev, i64 score, u32 ticks, i32 mult = -1) {
        const usize before = pongs.size();
        REQUIRE(host.TriggerPodEvent(kEventPingId, PingPod{amount}));
        world.EventsBus().Flush();
        REQUIRE(pongs.size() == before + 1u);
        CHECK(pongs.back().module_rev == rev);
        CHECK(pongs.back().score == score);
        CHECK(pongs.back().ticks == ticks);
        if (mult >= 0) CHECK(pongs.back().multiplier == mult);
    }
};

TEST_CASE("module_hot_reload: flat_c_abi_state_handover_pod_events_and_rollback") {
    LogCapture logs;
    ResetLogLevels();
    SetStructuredLogSink(&CaptureModLogs, &logs);

    SimRuntime world;
    RNGHub rng{0x12345678ULL};
    GameHost host{world, nullptr, nullptr, nullptr, &rng};
    PodWatcher watch{world, host};

    std::vector<u64> generations;
    auto loaded = world.EventsBus().Subscribe<GameModuleLoadedEvent>([&](const auto& event) {
        generations.push_back(event.generation);
        CHECK(host.ReloadGeneration() == event.generation);
        CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
        host.Unload();
        CHECK(host.IsLoaded());
    });

    CHECK_FALSE(host.LoadDynamic(TEST_MODULE_BAD_ABI_PATH));
    CHECK_FALSE(host.IsLoaded());

    const std::filesystem::path rev1_path{TEST_MODULE_V1_PATH};
    REQUIRE(host.LoadDynamic((rev1_path.parent_path() / rev1_path.stem()).string()));
    REQUIRE(host.IsLoaded());
    REQUIRE(host.IsModuleContract());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == 1u);
    REQUIRE(GameHost::IsLibraryMapped(host.ShadowPath()));

    watch.TickFrames(3);
    watch.ExpectPing(2, 1u, 135, 3u);

    // A bad export or ABI must never quiesce the current game or re-fire a load event.
    const auto* original = host.ModuleApi();
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_V2_PATH, "MissingGameEntry"));
    CHECK(host.ModuleApi() == original);
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_BAD_ABI_PATH));
    REQUIRE(host.IsLoaded());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == 1u);
    CHECK(generations == std::vector<u64>{1});
    CHECK(host.ModuleApi() == original);
    watch.ExpectPing(1, 1u, 145, 3u);

    // Live shadow-copy hot-reload rev1 -> rev2 migrates all 64 unit records (schema 1 -> 2).
    const Str pre_v2_shadow = host.ShadowPath();
    REQUIRE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    CHECK_FALSE(GameHost::IsLibraryMapped(pre_v2_shadow));
    CHECK(GameHost::IsLibraryMapped(host.ShadowPath()));
    CHECK(host.ActiveGameId() == "contract.module.rev2");
    CHECK(host.ReloadGeneration() == 2u);
    CHECK(generations == std::vector<u64>{1, 2});

    host.Tick(1.0 / 60.0);
    host.Tick(1.0 / 60.0);
    watch.ExpectPing(1, 2u, 505, 5u, 3);

    REQUIRE(host.TriggerPodEvent(kEventQueryStatsId, QueryStatsPod{}));
    CHECK(watch.last_report.entity_count == kUnitCount);
    CHECK(watch.last_report.first_hp == 56);
    CHECK(watch.last_report.first_sp == 20);
    CHECK(watch.last_report.first_combo == 10);
    CHECK(watch.last_report.last_hp == 56 + static_cast<i64>(kUnitCount - 1u));
    CHECK(watch.last_report.last_sp == 20 + static_cast<i64>(kUnitCount - 1u));
    CHECK(watch.last_report.last_combo == 10);

    bool saw_game = false;
    bool saw_battle = false;
    bool saw_reload = false;
    for (const auto& [ch, msg] : logs.entries) {
        saw_game |= (ch == LogChannel::Game && msg.contains("test_module_v1"));
        saw_battle |= (ch == LogChannel::Battle && msg.contains("test_module_v2"));
        saw_reload |= (ch == LogChannel::HotReload && msg.contains("migrated module state"));
    }
    CHECK(saw_game);
    CHECK(saw_battle);
    CHECK(saw_reload);

    const Str rev2_shadow = host.ShadowPath();
    host.Unload();
    CHECK_FALSE(host.IsLoaded());
    CHECK_FALSE(GameHost::IsLibraryMapped(rev2_shadow));
}

TEST_CASE("module_hot_reload: same_path_rollback_and_invalid_module_recovery") {
    fixtures::TemporaryDirectory tmp;
    const std::filesystem::path live_path = tmp.Path() / "live_game_module.so";
    std::error_code ec;
    std::filesystem::copy_file(TEST_MODULE_V1_PATH, live_path, std::filesystem::copy_options::overwrite_existing, ec);
    REQUIRE(!ec);

    SimRuntime world;
    GameHost host{world};
    PodWatcher watch{world, host};
    REQUIRE(host.LoadDynamic(live_path.string()));
    const u64 gen = host.ReloadGeneration();
    const Str rev1_shadow = host.ShadowPath();
    REQUIRE(GameHost::IsLibraryMapped(rev1_shadow));

    watch.TickFrames(3);
    watch.ExpectPing(2, 1u, 135, 3u);

    // The source may change in place without invalidating the live shadow.
    std::filesystem::copy_file(TEST_MODULE_BAD_ABI_PATH, live_path, std::filesystem::copy_options::overwrite_existing,
                               ec);
    REQUIRE(!ec);
    const auto stamp = std::filesystem::last_write_time(live_path, ec);
    REQUIRE(!ec);
    std::filesystem::last_write_time(live_path, stamp + std::chrono::seconds(5), ec);
    REQUIRE(!ec);

    CHECK_FALSE(host.PollHotReload());
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == gen);
    CHECK(host.ShadowPath() == rev1_shadow);
    watch.ExpectPing(1, 1u, 145, 3u);

    // Reject partial writes before the active instance is disturbed.
    fixtures::WriteTextFile(live_path, "definitely not a shared object");
    CHECK_FALSE(host.ReloadDynamic(live_path.string()));
    CHECK(host.ActiveGameId() == "contract.module.rev1");

    auto truncated = fixtures::ReadHostFile(TEST_MODULE_V1_PATH);
    if (truncated.size() > 256u) truncated.resize(256u);
    fixtures::WriteBinaryFile(live_path, truncated);
    CHECK_FALSE(host.ReloadDynamic(live_path.string()));
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ReloadGeneration() == gen);
    watch.ExpectPing(1, 1u, 155, 3u);

    // Same-path recovery to valid rev2 within budget, retiring rev1 shadow.
    std::filesystem::copy_file(TEST_MODULE_V2_PATH, live_path, std::filesystem::copy_options::overwrite_existing, ec);
    REQUIRE(!ec);
    const auto reload_start = std::chrono::steady_clock::now();
    REQUIRE(host.ReloadDynamic(live_path.string()));
    const f64 reload_ms =
        std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - reload_start).count();
    CHECK_MESSAGE(reload_ms < 50.0, "Game hot reload exceeded 50 ms budget: " << reload_ms << " ms");
    CHECK(host.ActiveGameId() == "contract.module.rev2");
    CHECK(host.ReloadGeneration() == gen + 1u);
    CHECK_FALSE(GameHost::IsLibraryMapped(rev1_shadow));
    const Str rev2_shadow = host.ShadowPath();
    REQUIRE(GameHost::IsLibraryMapped(rev2_shadow));
    watch.ExpectPing(1, 2u, 455, 3u, 3);

    host.Unload();
    CHECK_FALSE(host.IsLoaded());
    CHECK_FALSE(GameHost::IsLibraryMapped(rev2_shadow));
}

TEST_CASE("module_hot_reload: direct_load_skips_shadow_copy_until_reload") {
    SimRuntime world;
    GameHost host{world};

    REQUIRE(host.LoadDynamic(TEST_MODULE_V1_PATH, nullptr, false));
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ShadowPath().empty());
    CHECK(host.ShadowDir().empty());
    CHECK(GameHost::IsLibraryMapped(TEST_MODULE_V1_PATH));

    host.Tick(1.0 / 60.0);
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_BAD_ABI_PATH));
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(host.ShadowPath().empty());
    CHECK(std::filesystem::exists(TEST_MODULE_V1_PATH));

    REQUIRE(host.RestartDynamic());
    CHECK(host.ReloadGeneration() == 2u);
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK_FALSE(host.ShadowPath().empty());
    REQUIRE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    CHECK(host.ActiveGameId() == "contract.module.rev2");
    REQUIRE_FALSE(host.ShadowPath().empty());
    CHECK(GameHost::IsLibraryMapped(host.ShadowPath()));
    CHECK_FALSE(GameHost::IsLibraryMapped(TEST_MODULE_V1_PATH));

    const Str rev2_shadow = host.ShadowPath();
    host.Unload();
    CHECK_FALSE(GameHost::IsLibraryMapped(rev2_shadow));
}

TEST_CASE("module_hot_reload: capture_failure_candidate_restore_isolation_and_still_mapped_dso") {
    SimRuntime world;
    GameHost host{world};
    PodWatcher watch{world, host};
    auto& bridge = world.Bridge();
    bridge.width = 1280u;
    bridge.height = 720u;

    u32 unload_events = 0u;
    auto sub_unload = world.EventsBus().Subscribe<GameModuleUnloadingEvent>(
        [&](const GameModuleUnloadingEvent&) { ++unload_events; });

    REQUIRE(host.LoadDynamic(TEST_MODULE_V1_PATH));
    host.Tick(1.0 / 60.0);
    host.Tick(1.0 / 60.0); // ticks = 2, score = 110

    bridge.frame.active_mode = "LIVE_MODE";
    bridge.frame.status_banner = "LIVE_BANNER";
    bridge.frame.camera.active = true;
    bridge.frame.camera.cut_epoch = 12u;
    bridge.frame.camera.target = Vec3{1.0f, 2.0f, 3.0f};
    bridge.frame.textures.clear();
    bridge.frame.audio_commands.clear();
    bridge.frame.ui_commands.show_screens.clear();

    // 1. State capture failure aborts before unloading old module.
    REQUIRE(host.TriggerPodEvent(kEventFailNextSerializeId, QueryStatsPod{}));
    const u32 unloads_before = unload_events;
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    CHECK(unload_events == unloads_before);
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    watch.ExpectPing(1, 1u, 120, 2u);

    // 2. Failing candidate restore never leaks render/audio/UI/HUD writes to live bridge.
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_V2_PATH, kFailingRestoreEntrySymbol));
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    CHECK(bridge.frame.active_mode == "LIVE_MODE");
    CHECK(bridge.frame.status_banner == "LIVE_BANNER");
    CHECK(bridge.frame.camera.cut_epoch == 12u);
    CHECK(bridge.frame.camera.target.x == doctest::Approx(1.0f));
    CHECK(bridge.frame.textures.empty());
    CHECK(bridge.frame.audio_commands.empty());
    CHECK(bridge.frame.ui_commands.show_screens.empty());
    watch.ExpectPing(1, 1u, 130, 2u);

    // 3. Externally pinned shadow DSO rejects reload cleanly; releasing pin allows reload.
    const Str pinned_shadow = host.ShadowPath();
    REQUIRE_FALSE(pinned_shadow.empty());
    platform::os::DynLib external_pin;
    REQUIRE(external_pin.Open(pinned_shadow));
    CHECK_FALSE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    CHECK(host.ActiveGameId() == "contract.module.rev1");
    watch.ExpectPing(1, 1u, 140, 2u);

    external_pin.Close();
    REQUIRE(host.ReloadDynamic(TEST_MODULE_V2_PATH));
    CHECK(host.ActiveGameId() == "contract.module.rev2");
    CHECK(host.ReloadGeneration() == 2u);
    CHECK_FALSE(GameHost::IsLibraryMapped(pinned_shadow));
    host.Unload();
}

} // namespace
