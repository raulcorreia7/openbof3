#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <engine/core/dynlib.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/world.hpp>

#include <doctest/doctest.h>

namespace {

using namespace engine::core;
using namespace engine::sim;
using namespace engine::core::literals;

void step_frames(SimWorld& world, GameHost& host, HostBridge& bridge, u32 count, u32 held = HostInputNone,
                 u32 pressed = HostInputNone) {
    constexpr f64 kDt = 1.0 / 60.0;
    for (u32 i = 0; i < count; ++i) {
        bridge.input.held_mask = held;
        bridge.input.pressed_mask = i == 0u ? pressed : HostInputNone;
        world.begin_frame(kDt);
        host.tick(kDt);
        world.end_frame();
    }
    bridge.input.held_mask = HostInputNone;
    bridge.input.pressed_mask = HostInputNone;
}

TEST_CASE("sandbox_module: exports_primary_game_module_api_without_legacy_symbols") {
    DynLib lib;
    REQUIRE(lib.open(SANDBOX_GAME_PATH));
    CHECK(lib.symbol(ENGINE_GAME_MODULE_SYMBOL) != nullptr);
    CHECK(lib.symbol("engine_game_get_api") == nullptr);
    CHECK(lib.symbol("openbof3_game_get_api") == nullptr);
    lib.close();
}

TEST_CASE("sandbox_module: end_to_end_play_hud_reload_handover_and_reset") {
    SimWorld world;
    GameHost host{world};
    auto& bridge = world.registry().ctx().emplace<HostBridge>();
    bridge.width = 1280u;
    bridge.height = 720u;

    // Auto-negotiation must pick engine_game_module_get_api (GameModuleApi) over legacy GameApi.
    REQUIRE(host.load_dynamic(SANDBOX_GAME_PATH));
    REQUIRE(host.is_loaded());
    REQUIRE(host.is_module_contract());
    CHECK(host.game_module_api() != nullptr);
    CHECK(host.game_api() == nullptr);
    CHECK(engine_validate_game_module_abi(host.game_module_api()));
    CHECK(host.active_game_id() == "sandbox.tc");
    CHECK(world.scheduler().has_system("sandbox.rover_step"_id));

    const u32 expected_flags = ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER |
                               ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT;
    CHECK((host.game_module_api()->flags & expected_flags) == expected_flags);

    // Initial render extract publishes field quads, rover arrow triangle, labels, and telemetry.
    host.render_extract(1.0);
    const auto& frame = bridge.frame;
    CHECK(frame.active_mode == "Sandbox Rover");
    CHECK(frame.location == "Horizon Field");
    CHECK(frame.status_banner == "Exploring");
    CHECK(frame.position.x == doctest::Approx(12.0f));
    CHECK(frame.position.z == doctest::Approx(35.0f));
    CHECK_FALSE(frame.quads.empty());
    CHECK(frame.triangles.size() == 1u);
    REQUIRE(frame.labels.size() == 3u);
    CHECK(frame.labels[0].text == "HORIZON ROVER");
    CHECK(frame.labels[1].text == "BEACONS 0/6");
    CHECK(frame.counter("beacons").value_or(999u) == 0u);
    CHECK(frame.counter("total_beacons").value_or(0u) == 6u);
    CHECK(frame.counter("steps").value_or(999u) == 0u);
    CHECK(frame.counter("resets").value_or(999u) == 0u);

    // Drive right 60 ticks (x: 12 -> 38) and up 50 ticks (z: 35 -> ~13.3) to collect beacon #0 at (38, 14).
    step_frames(world, host, bridge, 60u, HostInputRight);
    step_frames(world, host, bridge, 50u, HostInputUp);
    host.render_extract(1.0);
    const f32 pre_reload_x = frame.position.x;
    const f32 pre_reload_z = frame.position.z;
    CHECK(pre_reload_x == doctest::Approx(38.0f).epsilon(0.05));
    CHECK(pre_reload_z < 20.0f);
    CHECK(frame.counter("beacons").value_or(0u) == 1u);
    CHECK(frame.counter("steps").value_or(0u) == 110u);
    CHECK(frame.labels[1].text == "BEACONS 1/6");

    // Hot-reload preserves exact rover position, collected beacons, and step count via binary handover.
    const u64 gen_before = host.reload_generation();
    REQUIRE(host.reload_dynamic(SANDBOX_GAME_PATH));
    CHECK(host.is_module_contract());
    CHECK(host.reload_generation() == gen_before + 1u);
    CHECK(world.scheduler().has_system("sandbox.rover_step"_id));
    host.render_extract(1.0);
    CHECK(frame.position.x == doctest::Approx(pre_reload_x));
    CHECK(frame.position.z == doctest::Approx(pre_reload_z));
    CHECK(frame.counter("beacons").value_or(0u) == 1u);
    CHECK(frame.counter("steps").value_or(0u) == 110u);

    // Confirm resets rover to spawn, restores beacons, and increments resets counter.
    step_frames(world, host, bridge, 1u, HostInputNone, HostInputConfirm);
    host.render_extract(1.0);
    CHECK(frame.position.x == doctest::Approx(12.0f));
    CHECK(frame.position.z == doctest::Approx(35.0f));
    CHECK(frame.counter("beacons").value_or(999u) == 0u);
    CHECK(frame.counter("resets").value_or(0u) == 1u);
    CHECK(frame.counter("steps").value_or(0u) == 111u);
    CHECK(frame.labels[1].text == "BEACONS 0/6");

    // Clean unload removes registered sandbox system.
    host.unload();
    CHECK_FALSE(host.is_loaded());
    CHECK_FALSE(world.scheduler().has_system("sandbox.rover_step"_id));
}

TEST_CASE("sandbox_module: explicit_symbol_load_succeeds") {
    SimWorld world;
    GameHost host{world};
    REQUIRE(host.load_dynamic(SANDBOX_GAME_PATH, ENGINE_GAME_MODULE_SYMBOL));
    CHECK(host.is_module_contract());
    CHECK(host.active_game_id() == "sandbox.tc");
    host.unload();
}

} // namespace
