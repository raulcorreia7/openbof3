#include <engine/sim/game_host.hpp>

#include "test_module_shared.hpp"

#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <vector>

namespace {

using namespace engine::sim;
using namespace engine::core;
using namespace test_contract;

struct LogCapture {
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

    // Host subscribes to PodBoundaryEvent strictly on its OWN engine-side EventBus (entt::dispatcher).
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

    set_structured_log_sink(nullptr, nullptr);
    reset_log_levels();
}

} // namespace
