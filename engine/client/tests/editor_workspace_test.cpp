#include <engine/client/editor_workspace.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/world.hpp>

#include <doctest/doctest.h>

namespace {

using namespace client;
using namespace core;
using namespace sim;

TEST_CASE("editor_workspace: closed state emits zero geometry and toggles cleanly") {
    EditorWorkspace ws;
    CHECK_FALSE(ws.IsOpen());
    CHECK(ws.PlayMode() == EditorPlayMode::Edit);

    RenderFrameOutput frame;
    frame.camera.active = true;
    frame.camera.distance = 10.0f;
    EditorSnapshot snap{};
    ws.Draw(frame, snap, 1280u, 720u);
    CHECK(frame.quads.empty());
    CHECK(frame.labels.empty());
    CHECK(frame.triangles.empty());

    ws.Toggle();
    CHECK(ws.IsOpen());
    ws.SetOpen(false);
    CHECK_FALSE(ws.IsOpen());
}

TEST_CASE("editor_workspace: play-in-editor snapshots and restores SimWorld across play and stop") {
    SimWorld world;
    const entt::entity e = world.Registry().create();
    world.Registry().emplace<Transform>(e, Transform{Vec3{1.0f, 2.0f, 3.0f}});

    EditorWorkspace ws;
    ws.SetOpen(true);
    CHECK(ws.Play(world, nullptr));
    CHECK(ws.PlayMode() == EditorPlayMode::Playing);
    CHECK(ws.HasEditSnapshot());

    world.Registry().get<Transform>(e).position = Vec3{9.0f, 8.0f, 7.0f};
    CHECK(ws.Pause());
    CHECK(ws.PlayMode() == EditorPlayMode::Paused);
    CHECK(ws.Step(world, nullptr));
    CHECK(ws.PlayMode() == EditorPlayMode::Stepping);
    CHECK(ws.ConsumeStepTick());
    CHECK(ws.PlayMode() == EditorPlayMode::Paused);
    CHECK_FALSE(ws.ConsumeStepTick());

    CHECK(ws.Stop(world, nullptr));
    CHECK(ws.PlayMode() == EditorPlayMode::Edit);
    CHECK_FALSE(ws.HasEditSnapshot());
    const Vec3 restored = world.Registry().get<Transform>(e).position;
    CHECK(restored.x == doctest::Approx(1.0f));
    CHECK(restored.y == doctest::Approx(2.0f));
    CHECK(restored.z == doctest::Approx(3.0f));
}

TEST_CASE("editor_workspace: draw/reclaim isolate layers and restore freecam and environment overrides") {
    SimWorld world;
    const entt::entity e = world.Registry().create();
    world.Registry().emplace<Transform>(e, Transform{Vec3{0.0f, 0.0f, 0.0f}});

    RenderFrameOutput frame;
    frame.camera.active = true;
    frame.camera.target = {0.0f, 0.0f, 0.0f};
    frame.camera.angles = {0.3f, 0.0f, 0.2f};
    frame.camera.distance = 10.0f;
    frame.camera.allow_widescreen = true;
    frame.environment.time_of_day = 12.0f;
    frame.counters.emplace_back("fps_hint", 60u);

    EditorWorkspace ws;
    ws.SetOpen(true);
    ws.SetSelectedEntity(static_cast<u32>(entt::to_integral(e)));
    ws.SetFreeCamEnabled(true, &frame);
    ws.FreeCam().yaw = 1.1f;
    ws.Environment().active = true;
    ws.Environment().time_of_day = 21.5f;
    ws.Environment().hd_lighting = true;

    EditorSnapshot snap{};
    snap.world = &world;
    snap.game_path = "libtest_game.so";
    ws.RecordFrame(16.6, 1u, frame);

    for (const EditorBottomTab tab : {EditorBottomTab::Console, EditorBottomTab::Project, EditorBottomTab::Profiler}) {
        ws.SetBottomTab(tab);
        ws.Draw(frame, snap, 1280u, 720u);
        CHECK_FALSE(frame.quads.empty());
        CHECK_FALSE(frame.labels.empty());
        CHECK_FALSE(frame.triangles.empty());
        CHECK(frame.camera.angles.z == doctest::Approx(1.1f));
        CHECK(frame.environment.time_of_day == doctest::Approx(21.5f));
        CHECK(frame.environment.hd_lighting);
        for (const auto& q : frame.quads) CHECK(q.layer >= kEditorLayerBase);
        for (const auto& l : frame.labels) CHECK(l.layer >= kEditorLayerBase);
        for (const auto& t : frame.triangles) CHECK(t.layer == kEditorGizmoLayer);

        ws.Reclaim(frame);
        CHECK(frame.quads.empty());
        CHECK(frame.labels.empty());
        CHECK(frame.triangles.empty());
        CHECK(frame.camera.angles.z == doctest::Approx(0.2f));
        CHECK(frame.environment.time_of_day == doctest::Approx(12.0f));
        CHECK_FALSE(frame.environment.hd_lighting);
    }

    CHECK(ParseEditorBottomTab("luau") == EditorBottomTab::Console);
    CHECK(ParseEditorBottomTab("prototypes") == EditorBottomTab::Project);
    CHECK(ParseEditorBottomTab("memory") == EditorBottomTab::Profiler);
    CHECK(ParseEditorBottomTab("unknown") == std::nullopt);
}

TEST_CASE("editor_workspace: mouse hit-testing drives toolbar buttons, timescale, and right-drag freecam") {
    SimWorld world;
    RenderFrameOutput frame;
    frame.camera.active = true;
    frame.camera.distance = 12.0f;

    EditorWorkspace ws;
    ws.SetOpen(true);
    EditorSnapshot snap{};
    snap.world = &world;
    ws.Draw(frame, snap, 1280u, 720u);

    u32 game_reloads = 0u;
    EditorActions actions{};
    actions.reload_game = [&] { ++game_reloads; };

    const auto click_action = [&](EditorActionId target) {
        for (const auto& hit : ws.HitRects()) {
            if (hit.action != target) continue;
            MouseState ms{};
            ms.normalized_pos = {hit.x + hit.w * 0.5f, hit.y + hit.h * 0.5f};
            ms.held_buttons = kMouseButtonLeft;
            ms.pressed_buttons = kMouseButtonLeft;
            return ws.HandleMouse(ms, frame, &world, nullptr, actions);
        }
        return false;
    };

    CHECK(click_action(EditorActionId::Play));
    CHECK(ws.PlayMode() == EditorPlayMode::Playing);
    CHECK(click_action(EditorActionId::CycleTimeScale));
    CHECK(ws.TimeScale() == doctest::Approx(2.0f));
    CHECK(click_action(EditorActionId::ReloadGame));
    CHECK(game_reloads == 1u);
    CHECK(click_action(EditorActionId::Stop));
    CHECK(ws.PlayMode() == EditorPlayMode::Edit);
    CHECK(click_action(EditorActionId::SelectTabProfiler));
    CHECK(ws.BottomTab() == EditorBottomTab::Profiler);

    // Right-mouse drag inside center viewport auto-enables FreeCam and orbits yaw/pitch.
    MouseState rmb_down{};
    rmb_down.normalized_pos = {0.5f, 0.4f};
    rmb_down.held_buttons = kMouseButtonRight;
    rmb_down.pressed_buttons = kMouseButtonRight;
    CHECK(ws.HandleMouse(rmb_down, frame, &world, nullptr, actions));
    CHECK(ws.FreeCam().enabled);
    const f32 prev_yaw = ws.FreeCam().yaw;
    MouseState rmb_drag = rmb_down;
    rmb_drag.pressed_buttons = 0u;
    rmb_drag.normalized_pos = {0.6f, 0.45f};
    CHECK(ws.HandleMouse(rmb_drag, frame, &world, nullptr, actions));
    CHECK(ws.FreeCam().yaw < prev_yaw);

    ws.Reclaim(frame);
}

TEST_CASE("editor_workspace: gizmo lines clip to viewport and empty SimWorld selects scene actors") {
    SimWorld empty_world;
    RenderFrameOutput frame;
    frame.camera.active = true;
    frame.camera.target = {0.0f, 0.0f, 0.0f};
    frame.camera.angles = {-0.52f, 0.0f, 0.78f};
    frame.camera.distance = 8.0f;
    frame.camera.focal_length = 2.0f;
    frame.camera.allow_widescreen = true;

    SceneSprite actor0{};
    actor0.position = {0.0f, 0.0f, 0.0f};
    actor0.size = {1.0f, 1.5f};
    actor0.texture_id = 101u;
    SceneSprite actor1{};
    actor1.position = {2.5f, 0.0f, -1.5f};
    actor1.size = {1.2f, 1.8f};
    actor1.texture_id = 202u;
    actor1.mirror = true;
    frame.world_sprites.push_back(actor0);
    frame.world_sprites.push_back(actor1);

    EditorWorkspace ws;
    ws.SetOpen(true);
    EditorSnapshot snap{};
    snap.world = &empty_world;
    ws.Draw(frame, snap, 1280u, 720u);

    constexpr f32 kEps = 1e-4f;
    constexpr f32 kMinX = 0.21f;
    constexpr f32 kMaxX = 0.77f;
    constexpr f32 kMinY = 0.08f;
    constexpr f32 kMaxY = 0.73f;
    REQUIRE_FALSE(frame.triangles.empty());
    for (const auto& tri : frame.triangles) {
        for (const Vec2 v : {tri.a, tri.b, tri.c}) {
            CHECK(v.x >= kMinX - kEps);
            CHECK(v.x <= kMaxX + kEps);
            CHECK(v.y >= kMinY - kEps);
            CHECK(v.y <= kMaxY + kEps);
        }
    }

    bool has_scene_actors_hdr = false;
    for (const auto& lbl : frame.labels) {
        if (lbl.text == "Scene Actors (2)") has_scene_actors_hdr = true;
    }
    CHECK(has_scene_actors_hdr);

    bool clicked_actor1 = false;
    EditorActions actions{};
    for (const auto& hit : ws.HitRects()) {
        if (hit.action != EditorActionId::SelectEntity || hit.payload != 1u) continue;
        MouseState ms{};
        ms.normalized_pos = {hit.x + hit.w * 0.5f, hit.y + hit.h * 0.5f};
        ms.held_buttons = kMouseButtonLeft;
        ms.pressed_buttons = kMouseButtonLeft;
        clicked_actor1 = ws.HandleMouse(ms, frame, &empty_world, nullptr, actions);
        break;
    }
    CHECK(clicked_actor1);
    CHECK(ws.SelectedEntity() == 1u);

    ws.Draw(frame, snap, 1280u, 720u);
    bool has_inspector_actor1 = false;
    bool has_inspector_pos1 = false;
    bool has_inspector_tex1 = false;
    for (const auto& lbl : frame.labels) {
        if (lbl.text == "Scene Actor #1") has_inspector_actor1 = true;
        if (lbl.text == "Pos (2.50, 0.00, -1.50)") has_inspector_pos1 = true;
        if (lbl.text == "Tex:202 Mirror:Y") has_inspector_tex1 = true;
    }
    CHECK(has_inspector_actor1);
    CHECK(has_inspector_pos1);
    CHECK(has_inspector_tex1);

    ws.Reclaim(frame);
}

} // namespace
