#include <engine/sim/game_host.hpp>

#include "test_module_shared.hpp"

#include <chrono>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

using namespace engine::sim;
using namespace engine::core;
using namespace test_contract;

struct LogCapture {
    ~LogCapture() {
        set_structured_log_sink(nullptr, nullptr);
        reset_log_levels();
    }

    std::vector<std::pair<LogChannel, Str>> entries;
};

void capture_mod_logs(const LogRecord& rec, void* ud) {
    auto* cap = static_cast<LogCapture*>(ud);
    cap->entries.emplace_back(rec.channel, Str(rec.message.view()));
}

TEST_CASE("module_hot_reload: flat_c_abi_state_handover_pod_events_and_rollback") {
    LogCapture logs;
    reset_log_levels();
    set_structured_log_sink(&capture_mod_logs, &logs);

    SimWorld world;
    RngHub rng{0x12345678ULL};
    GameHost host{world, nullptr, nullptr, nullptr, &rng};

    std::vector<u64> generations;
    auto loaded = world.event_bus().subscribe<GameModuleLoadedEvent>([&](const auto& event) {
        generations.push_back(event.generation);
        CHECK(host.reload_generation() == event.generation);
        CHECK_FALSE(host.reload_dynamic(TEST_MODULE_V2_PATH));
        host.unload();
        CHECK(host.is_loaded());
    });
    std::vector<PongPod> pongs;
    StatsReportPod last_report{};
    auto sub_pod = world.event_bus().subscribe<PodBoundaryEvent>([&](const PodBoundaryEvent& ev) {
        if (ev.type_id == kEventPongId && ev.payload.size() == sizeof(PongPod)) {
            PongPod p{};
            std::memcpy(&p, ev.payload.data(), sizeof(p));
            pongs.push_back(p);
        } else if (ev.type_id == kEventStatsReportId && ev.payload.size() == sizeof(StatsReportPod)) {
            std::memcpy(&last_report, ev.payload.data(), sizeof(last_report));
        }
    });

    // 1. Reject bad-ABI shared module cleanly
    CHECK_FALSE(host.load_dynamic(TEST_MODULE_BAD_ABI_PATH));
    CHECK_FALSE(host.is_loaded());

    // 2. Load rev1 via cross-platform stem resolution (no .so/.dll/.dylib extension!)
    const std::filesystem::path rev1_path{TEST_MODULE_V1_PATH};
    const Str rev1_stem = (rev1_path.parent_path() / rev1_path.stem()).string();
    REQUIRE(host.load_dynamic(rev1_stem));
    REQUIRE(host.is_loaded());
    REQUIRE(host.is_module_contract());
    CHECK(host.active_game_id() == "contract.module.rev1");
    CHECK(host.reload_generation() == 1u);
    const Str rev1_shadow = host.shadow_path();
    REQUIRE(GameHost::is_library_mapped(rev1_shadow));

    // Tick rev1 3 times: hp += 6 (56 + i), score = 100 + 15 = 115, ticks = 3
    for (int t = 0; t < 3; ++t) {
        world.begin_frame(1.0 / 60.0);
        host.tick(1.0 / 60.0);
        world.end_frame();
    }

    // Flat C POD Ping -> module-local entt::dispatcher -> Flat C POD Pong (+20 -> score = 135)
    REQUIRE(host.trigger_pod_event(kEventPingId, PingPod{2}));
    world.event_bus().flush();
    REQUIRE(pongs.size() == 1u);
    CHECK(pongs.back().module_rev == 1u);
    CHECK(pongs.back().score == 135);
    CHECK(pongs.back().ticks == 3u);

    // 3. Failed reload onto bad-ABI module MUST roll back cleanly to rev1 with versioned state restored!
    CHECK_FALSE(host.reload_dynamic(TEST_MODULE_BAD_ABI_PATH));
    REQUIRE(host.is_loaded());
    CHECK(host.active_game_id() == "contract.module.rev1");
    CHECK(host.reload_generation() == 1u);

    CHECK(generations == std::vector<u64>{1, 1});
    // Rolled-back rev1 still handles POD events with preserved score=135 & ticks=3 (+10 -> score=145)
    REQUIRE(host.trigger_pod_event(kEventPingId, PingPod{1}));
    world.event_bus().flush();
    REQUIRE(pongs.size() == 2u);
    CHECK(pongs.back().module_rev == 1u);
    CHECK(pongs.back().score == 145);
    CHECK(pongs.back().ticks == 3u);

    // 4. Live shadow-copy hot-reload rev1 -> rev2 with versioned binary snapshot handover (schema 1 -> 2)
    //    Migrates all 64 entities across module-private EnTT registries with zero EnTT/STL crossing the DLL!
    const Str pre_v2_shadow = host.shadow_path();
    REQUIRE(host.reload_dynamic(TEST_MODULE_V2_PATH));
    CHECK_FALSE(GameHost::is_library_mapped(pre_v2_shadow));
    CHECK(GameHost::is_library_mapped(host.shadow_path()));
    CHECK(host.active_game_id() == "contract.module.rev2");
    CHECK(host.reload_generation() == 2u);
    CHECK(generations == std::vector<u64>{1, 1, 2});

    // Tick rev2 twice: combo += 10, ticks 3 -> 5, score = 145 + 2*(10*3) = 205
    host.tick(1.0 / 60.0);
    host.tick(1.0 / 60.0);

    // Flat C POD Ping on rev2: +1 * 100 * 3 = +300 -> score = 505
    REQUIRE(host.trigger_pod_event(kEventPingId, PingPod{1}));
    world.event_bus().flush();
    REQUIRE(pongs.size() == 3u);
    CHECK(pongs.back().module_rev == 2u);
    CHECK(pongs.back().score == 505);
    CHECK(pongs.back().ticks == 5u);
    CHECK(pongs.back().multiplier == 3);

    // Query migrated entity stats strictly through flat C POD event bridge
    REQUIRE(host.trigger_pod_event(kEventQueryStatsId, QueryStatsPod{}));
    CHECK(last_report.entity_count == kUnitCount);
    CHECK(last_report.first_hp == 56);
    CHECK(last_report.first_sp == 20);
    CHECK(last_report.first_combo == 10);
    CHECK(last_report.last_hp == 56 + static_cast<int64_t>(kUnitCount - 1u));
    CHECK(last_report.last_sp == 20 + static_cast<int64_t>(kUnitCount - 1u));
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

    const Str rev2_shadow = host.shadow_path();
    host.unload();
    CHECK_FALSE(host.is_loaded());
    CHECK_FALSE(GameHost::is_library_mapped(rev2_shadow));
}

TEST_CASE("module_hot_reload: same_path_rollback_and_invalid_module_recovery") {
    auto tmp_dir = create_private_temp_dir("engine_module_reload_");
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

    SimWorld world;
    GameHost host{world};
    REQUIRE(host.load_dynamic(live_path.string()));
    REQUIRE(host.is_loaded());
    REQUIRE(host.is_module_contract());
    CHECK(host.active_game_id() == "contract.module.rev1");
    const u64 gen = host.reload_generation();
    const Str rev1_shadow = host.shadow_path();
    REQUIRE(GameHost::is_library_mapped(rev1_shadow));

    // 3 ticks: score = 100 + 15 = 115, ticks = 3, first hp = 56.
    for (int t = 0; t < 3; ++t) {
        world.begin_frame(1.0 / 60.0);
        host.tick(1.0 / 60.0);
        world.end_frame();
    }

    std::vector<PongPod> pongs;
    auto sub_pod = world.event_bus().subscribe<PodBoundaryEvent>([&](const PodBoundaryEvent& ev) {
        if (ev.type_id == kEventPongId && ev.payload.size() == sizeof(PongPod)) {
            PongPod p{};
            std::memcpy(&p, ev.payload.data(), sizeof(p));
            pongs.push_back(p);
        }
    });

    REQUIRE(host.trigger_pod_event(kEventPingId, PingPod{2}));
    world.event_bus().flush();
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

    CHECK_FALSE(host.poll_hot_reload());
    REQUIRE(host.is_loaded());
    CHECK(host.is_module_contract());
    CHECK(host.active_game_id() == "contract.module.rev1");
    CHECK(host.reload_generation() == gen);
    CHECK(host.shadow_path() == rev1_shadow);
    REQUIRE(GameHost::is_library_mapped(rev1_shadow));

    // State handover survived the rollback: score = 135 + 1*10 = 145, ticks remains 3.
    REQUIRE(host.trigger_pod_event(kEventPingId, PingPod{1}));
    world.event_bus().flush();
    REQUIRE(pongs.size() == 2u);
    CHECK(pongs.back().module_rev == 1u);
    CHECK(pongs.back().score == 145);
    CHECK(pongs.back().ticks == 3u);

    // Non-ELF bytes at the same path are rejected and rolled back.
    {
        std::ofstream out(live_path, std::ios::binary | std::ios::trunc);
        out << "definitely not a shared object";
    }
    CHECK_FALSE(host.reload_dynamic(live_path.string()));
    REQUIRE(host.is_loaded());
    CHECK(host.active_game_id() == "contract.module.rev1");
    CHECK(host.reload_generation() == gen);
    REQUIRE(GameHost::is_library_mapped(host.shadow_path()));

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
    CHECK_FALSE(host.reload_dynamic(live_path.string()));
    REQUIRE(host.is_loaded());
    CHECK(host.active_game_id() == "contract.module.rev1");
    CHECK(host.reload_generation() == gen);

    // State still preserved after both invalid-candidate failures (score 145 + 10 = 155, ticks 3).
    REQUIRE(host.trigger_pod_event(kEventPingId, PingPod{1}));
    world.event_bus().flush();
    REQUIRE(pongs.size() == 3u);
    CHECK(pongs.back().score == 155);
    CHECK(pongs.back().ticks == 3u);

    // Same-path recovery: valid rev2 replaces the file and migrates state, retiring rev1's shadow.
    std::filesystem::copy_file(TEST_MODULE_V2_PATH, live_path, std::filesystem::copy_options::overwrite_existing, ec);
    REQUIRE(!ec);
    REQUIRE(host.reload_dynamic(live_path.string()));
    CHECK(host.active_game_id() == "contract.module.rev2");
    CHECK(host.reload_generation() == gen + 1u);
    CHECK_FALSE(GameHost::is_library_mapped(rev1_shadow));
    const Str rev2_shadow = host.shadow_path();
    REQUIRE(GameHost::is_library_mapped(rev2_shadow));

    REQUIRE(host.trigger_pod_event(kEventPingId, PingPod{1}));
    world.event_bus().flush();
    REQUIRE(pongs.size() == 4u);
    CHECK(pongs.back().module_rev == 2u);
    CHECK(pongs.back().score == 455);
    CHECK(pongs.back().ticks == 3u);
    CHECK(pongs.back().multiplier == 3);

    host.unload();
    CHECK_FALSE(host.is_loaded());
    CHECK_FALSE(GameHost::is_library_mapped(rev2_shadow));
}

} // namespace
