#include <engine/client/interpolation.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include <doctest/doctest.h>

TEST_CASE("hosts/client LateInputLatch forwards repeated_mask, look axes, and triggers into GameInput") {
    sim::SimWorld world;
    auto& bridge = world.Registry().ctx().emplace<sim::HostBridge>();
    sim::GameHost host(world);

    sim::LateInputLatch latch;
    latch.Publish(sim::HostInputUp | sim::HostInputAction, sim::HostInputConfirm, 0.5f, -0.75f,
                  sim::HostInputUp | sim::HostInputDown, 0.4f, -0.6f, 0.85f, 0.35f);
    // Second publish before sim tick OR-accumulates pressed and repeated edges.
    latch.Publish(sim::HostInputUp | sim::HostInputAction, sim::HostInputCancel, 0.5f, -0.75f, sim::HostInputLeft, 0.4f,
                  -0.6f, 0.85f, 0.35f);

    const sim::InputSnapshot latched = latch.Latch(true);
    CHECK(latched.held_mask == (sim::HostInputUp | sim::HostInputAction));
    CHECK(latched.pressed_mask == (sim::HostInputConfirm | sim::HostInputCancel));
    CHECK(latched.repeated_mask == (sim::HostInputUp | sim::HostInputDown | sim::HostInputLeft));
    CHECK(latched.move_x == doctest::Approx(0.5f));
    CHECK(latched.move_y == doctest::Approx(-0.75f));
    CHECK(latched.look_x == doctest::Approx(0.4f));
    CHECK(latched.look_y == doctest::Approx(-0.6f));
    CHECK(latched.trigger_l == doctest::Approx(0.85f));
    CHECK(latched.trigger_r == doctest::Approx(0.35f));

    // Verify end-to-end delivery into contract::GameInput via GameHost's C11 read_input service.
    bridge.input = latched;
    contract::GameInput game_in{};
    const auto& svc = host.Services();
    REQUIRE(svc.read_input != nullptr);
    REQUIRE(svc.read_input(svc.host, &game_in));
    CHECK(game_in.held_mask == latched.held_mask);
    CHECK(game_in.pressed_mask == latched.pressed_mask);
    CHECK(game_in.repeated_mask == latched.repeated_mask);
    CHECK(game_in.move_x == doctest::Approx(0.5f));
    CHECK(game_in.move_y == doctest::Approx(-0.75f));
    CHECK(game_in.look_x == doctest::Approx(0.4f));
    CHECK(game_in.look_y == doctest::Approx(-0.6f));
    CHECK(game_in.trigger_l == doctest::Approx(0.85f));
    CHECK(game_in.trigger_r == doctest::Approx(0.35f));

    // Second latch clears edge accumulators while preserving held/analog state.
    const sim::InputSnapshot next = latch.Latch(true);
    CHECK(next.pressed_mask == 0u);
    CHECK(next.repeated_mask == 0u);
    CHECK(next.held_mask == latched.held_mask);
    CHECK(next.look_x == doctest::Approx(0.4f));
    CHECK(next.trigger_l == doctest::Approx(0.85f));
}
