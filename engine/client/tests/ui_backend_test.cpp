#include <engine/client/ui_backend.hpp>
#include <engine/core/memory/arena.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace client;
using namespace core;
using namespace core::literals;

constexpr StrView kSampleDocument = R"(
schema = 1

[root]
id = "hud"
kind = "panel"
width = 320
height = 120
)";

constexpr StrView kReloadedDocument = R"(
schema = 1

[root]
id = "hud_reloaded"
kind = "panel"
width = 400
height = 160
)";

void ExerciseBackend(IUIBackend& backend, StrView doc_source, StrView reloaded_source) {
    core::VirtualArena arena;
    ArenaUIDrawList draw_list(arena, 128u);

    const StrID doc_id = "hud.main"_id;
    CHECK(backend.MountDocument(doc_id, doc_source));
    CHECK(!backend.MountDocument(StrID{}, doc_source));
    backend.SetTheme(UIThemeSpec{.id = "dark"_id, .scale = 1.25f});
    backend.BindModel("player.name", Str{"Hero"});
    backend.MarkDirty(doc_id);

    const u64 toast_id = backend.PushNotification(NotificationRequest{
        .severity = NotificationSeverity::Info,
        .title = "Ready",
        .ttl_sec = 3.0f,
    });
    CHECK(toast_id != 0u);

    CHECK(backend.HandleInput(UIInputEvent::PointerMove(100.0f, 200.0f)));
    CHECK(backend.HandleInput(UIInputEvent::ImeCommit("abc")));

    draw_list.Reset();
    const usize drawn = backend.Render(UIRenderTarget{
        .viewport_w = 1280.0f,
        .viewport_h = 720.0f,
        .dpi_scale = 1.0f,
        .draw_list = &draw_list,
    });
    CHECK(drawn >= 2u);
    CHECK(draw_list.Count() == drawn);

    // Gamepad cancel button dismisses the notification.
    CHECK(backend.HandleInput(UIInputEvent::GamepadButton(1u, true)));
    backend.Update(1.0f / 60.0f);

    CHECK(backend.HotReload(doc_id, reloaded_source));
    CHECK(!backend.HotReload("missing"_id, reloaded_source));
    CHECK(backend.UnmountDocument(doc_id));
    CHECK(!backend.UnmountDocument(doc_id));
}

TEST_CASE("ui_backend: NativeOverlayBackend conforms to IUIBackend") {
    NativeOverlayBackend native;
    CHECK(native.BackendName() == "native_overlay");
    ExerciseBackend(native, kSampleDocument, kReloadedDocument);
    CHECK(native.MountedCount() == 0u);
    CHECK(native.LastImeText() == "abc");
    CHECK(native.PointerPosition().x == doctest::Approx(100.0f));
    CHECK(native.Notifications().empty());
}

TEST_CASE("ui_backend: RmlUiBackend conforms to IUIBackend and rejects bad hot reload") {
    RmlUiBackend rml;
    CHECK(rml.BackendName() == "rmlui");
    ExerciseBackend(rml, "<rml><body><panel style=\"width:200px;height:60px\">Hello</panel></body></rml>",
                    "<rml><body><panel style=\"width:240px;height:80px\">Updated</panel></body></rml>");
    CHECK(!rml.MountDocument("bad"_id, "<rml><body>unclosed"));
    CHECK(rml.MountedCount() == 0u);
    CHECK(rml.RenderBridge().LiveCount() == 0u);
}

TEST_CASE("ui_backend: RmlUiBackend parses Flexbox CSS, interpolates model keys, emits text, and stacks toasts") {
    core::VirtualArena arena;
    ArenaUIDrawList draw_list(arena, 128u);
    RmlUiBackend rml;
    constexpr StrView kRml = R"(
<rml>
<head>
<style>
.bar { width: 300px; height: 48px; background-color: #203040; flex-direction: row; padding: 4px; }
</style>
</head>
<body>
<panel class="bar"><span>{{hud.title}}</span></panel>
</body>
</rml>
)";
    REQUIRE(rml.MountDocument("hud.rml"_id, kRml));
    rml.BindModel("hud.title", Str{"Party HP 120"});
    (void)rml.PushNotification(
        NotificationRequest{.severity = NotificationSeverity::Info, .title = "A", .ttl_sec = 3.0f});
    (void)rml.PushNotification(
        NotificationRequest{.severity = NotificationSeverity::Error, .title = "B", .ttl_sec = 3.0f});
    draw_list.Reset();
    const usize emitted = rml.Render(UIRenderTarget{1280.0f, 720.0f, 1.0f, &draw_list});
    CHECK(emitted >= 3u);
    REQUIRE(draw_list.LabelCount() == 1u);
    CHECK(draw_list.Labels()[0].text == "Party HP 120");
    REQUIRE(draw_list.Count() >= 3u);
    const f32 toast0_y = draw_list.Quads()[draw_list.Count() - 2u].rect.y;
    const f32 toast1_y = draw_list.Quads()[draw_list.Count() - 1u].rect.y;
    CHECK(toast1_y > toast0_y);
}

TEST_CASE("ui_backend: RmlRenderBridge compiles, renders, and releases geometry") {
    core::VirtualArena arena;
    ArenaUIDrawList draw_list(arena, 64u);
    RmlRenderBridge bridge;

    const std::array<RmlGeometryVertex, 4> verts = {
        RmlGeometryVertex{
            .position = Vec2{10.0f, 20.0f}, .color = Vec4{1.0f, 0.5f, 0.25f, 1.0f}, .uv = Vec2{0.0f, 0.0f}},
        RmlGeometryVertex{
            .position = Vec2{110.0f, 20.0f}, .color = Vec4{1.0f, 0.5f, 0.25f, 1.0f}, .uv = Vec2{1.0f, 0.0f}},
        RmlGeometryVertex{
            .position = Vec2{110.0f, 70.0f}, .color = Vec4{1.0f, 0.5f, 0.25f, 1.0f}, .uv = Vec2{1.0f, 1.0f}},
        RmlGeometryVertex{
            .position = Vec2{10.0f, 70.0f}, .color = Vec4{1.0f, 0.5f, 0.25f, 1.0f}, .uv = Vec2{0.0f, 1.0f}},
    };
    const std::array<i32, 6> indices = {0, 1, 2, 0, 2, 3};

    const RmlGeometryHandle handle = bridge.CompileGeometry(verts, indices, 3u);
    REQUIRE(handle.Valid());
    CHECK(bridge.LiveCount() == 1u);

    draw_list.Reset();
    CHECK(bridge.RenderGeometry(handle, Vec2{5.0f, 10.0f}, draw_list, 4u) == 1u);
    REQUIRE(draw_list.Count() == 1u);
    const UIDrawQuad& q = draw_list.Quads()[0];
    CHECK(q.rect.x == doctest::Approx(15.0f));
    CHECK(q.rect.y == doctest::Approx(30.0f));
    CHECK(q.rect.w == doctest::Approx(100.0f));
    CHECK(q.rect.h == doctest::Approx(50.0f));
    CHECK(q.texture_slot == 3u);
    CHECK(q.layer == 4u);

    CHECK(bridge.ReleaseGeometry(handle));
    CHECK(!bridge.ReleaseGeometry(handle));
    CHECK(bridge.LiveCount() == 0u);
    CHECK(bridge.RenderGeometry(handle, Vec2{0.0f, 0.0f}, draw_list, 0u) == 0u);
}

TEST_CASE("ui_backend: RmlUiBackend DataModelHandle hot-swaps live theme pack colors immediately") {
    core::VirtualArena arena;
    ArenaUIDrawList draw_list(arena, 64u);
    RmlUiBackend rml;
    REQUIRE(rml.ThemeModelHandle().Valid());
    REQUIRE(rml.MountDocument("theme.test"_id,
                              "<rml><body><panel style=\"width:200px;height:60px\">Panel</panel></body></rml>"));
    (void)rml.PushNotification(
        NotificationRequest{.severity = NotificationSeverity::Info, .title = "Swap", .ttl_sec = 10.0f});

    const UIThemeSpec warm{
        .id = "warm"_id,
        .accent_rgba = Vec4{0.95f, 0.45f, 0.10f, 1.0f},
        .scale = 1.0f,
    };
    const UIThemeSpec cool{
        .id = "cool"_id,
        .accent_rgba = Vec4{0.15f, 0.65f, 0.95f, 1.0f},
        .scale = 1.15f,
    };

    REQUIRE(rml.HotSwapThemePack(warm));
    CHECK(rml.ThemeBindings().theme_id == "warm"_id);
    CHECK(rml.ThemeBindings().generation == 1u);
    draw_list.Reset();
    REQUIRE(rml.Render(UIRenderTarget{1280.0f, 720.0f, 1.0f, &draw_list}) >= 2u);
    CHECK(draw_list.Quads()[draw_list.Count() - 1u].rgba.x == doctest::Approx(0.95f));

    REQUIRE(rml.HotSwapThemePack(cool));
    CHECK(rml.ThemeBindings().theme_id == "cool"_id);
    CHECK(rml.ThemeBindings().generation == 2u);
    CHECK(rml.ThemeDirtyCount() == 2u);
    draw_list.Reset();
    REQUIRE(rml.Render(UIRenderTarget{1280.0f, 720.0f, 1.0f, &draw_list}) >= 2u);
    CHECK(draw_list.Quads()[draw_list.Count() - 1u].rgba.z == doctest::Approx(0.95f));
}

} // namespace
