#include <engine/client/interpolation.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/rewind.hpp>

#include "../app/options.hpp"
#include "../media.hpp"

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

TEST_CASE("hosts/client Media::Update drains audio_triggers once per frame without accumulating") {
    client::Media media;
    REQUIRE(media.Open(core::DynLib{}, nullptr, nullptr, nullptr, true));

    sim::RenderFrameOutput frame{};
    auto push_sfx = [&frame](core::u64 id) {
        sim::AudioCommand cmd{};
        cmd.kind = sim::AudioCommand::Kind::PlaySound;
        cmd.id = id;
        cmd.gain = 0.85f;
        frame.audio_commands.push_back(cmd);
    };

    push_sfx(0u);
    push_sfx(1u);
    media.ApplyFrameAudio(frame);
    CHECK(frame.audio_commands.empty());
    CHECK(frame.audio_triggers.size() == 2u);

    media.Update(frame, 1.0 / 60.0);
    CHECK(frame.audio_triggers.empty());
    CHECK(media.LastTriggerCount() == 2u);

    // Next frame with no new commands must not replay prior triggers or retain them.
    media.Update(frame, 1.0 / 60.0);
    CHECK(frame.audio_triggers.empty());
    CHECK(media.LastTriggerCount() == 0u);
    CHECK(media.MovieState() == client::MoviePlaybackState::Idle);

    // Repeated single-trigger frames keep trigger queue drained to zero and count at 1.
    for (core::u64 i = 0u; i < 50u; ++i) {
        push_sfx(i % 4u);
        media.ApplyFrameAudio(frame);
        media.Update(frame, 1.0 / 60.0);
        CHECK(frame.audio_triggers.empty());
        CHECK(media.LastTriggerCount() == 1u);
    }
    media.Shutdown();
}

TEST_CASE("hosts/client Options parses --rewind-frames and --ui-rml and RewindBuffer steps back world state") {
    char arg0[] = "host_desktop";
    char arg1[] = "--standalone";
    char arg2[] = "--game";
    char arg3[] = "dummy.so";
    char arg4[] = "--rewind-frames";
    char arg5[] = "60";
    char arg6[] = "--ui-rml";
    char arg7[] = "hud.rml";
    char* argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6, arg7};
    const client::Options opts = client::ParseOptions(8, argv);
    CHECK(opts.rewind_frames == 60u);
    CHECK(opts.ui_rml == "hud.rml");

    sim::SimWorld world;
    sim::RewindBuffer rewind{sim::RewindConfig{.capacity = opts.rewind_frames}};
    const sim::Entity e = world.Registry().create();
    world.Registry().emplace<sim::Transform>(e, sim::Transform{.position = core::Vec3{1.0f, 2.0f, 3.0f}});
    REQUIRE(rewind.Push(1u, world));

    world.Registry().get<sim::Transform>(e).position = core::Vec3{9.0f, 8.0f, 7.0f};
    REQUIRE(rewind.Push(2u, world));
    REQUIRE(rewind.Size() == 2u);

    REQUIRE(rewind.StepBack(world));
    CHECK(rewind.Size() == 1u);
}
