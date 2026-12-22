#include <engine/base/arena.hpp>
#include <engine/client/ui_backend.hpp>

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

void exercise_backend(IUIBackend& backend, StrView doc_source, StrView reloaded_source) {
    core::VirtualArena arena;
    ArenaUIDrawList draw_list(arena, 128u);

    const StrID doc_id = "hud.main"_id;
    CHECK(backend.mount_document(doc_id, doc_source));
    CHECK(!backend.mount_document(StrID{}, doc_source));
    backend.set_theme(UIThemeSpec{.id = "dark"_id, .scale = 1.25f});
    backend.bind_model("player.name", Str{"Hero"});
    backend.mark_dirty(doc_id);

    const u64 toast_id = backend.push_notification(NotificationRequest{
        .severity = NotificationSeverity::Info,
        .title = "Ready",
        .ttl_sec = 3.0f,
    });
    CHECK(toast_id != 0u);

    CHECK(backend.handle_input(UIInputEvent::pointer_move(100.0f, 200.0f)));
    CHECK(backend.handle_input(UIInputEvent::ime_commit("abc")));

    draw_list.reset();
    const usize drawn = backend.render(UIRenderTarget{
        .viewport_w = 1280.0f,
        .viewport_h = 720.0f,
        .dpi_scale = 1.0f,
        .draw_list = &draw_list,
    });
    CHECK(drawn >= 2u);
    CHECK(draw_list.count() == drawn);

    // Gamepad cancel button dismisses the notification.
    CHECK(backend.handle_input(UIInputEvent::gamepad_button(1u, true)));
    backend.update(1.0f / 60.0f);

    CHECK(backend.hot_reload(doc_id, reloaded_source));
    CHECK(!backend.hot_reload("missing"_id, reloaded_source));
    CHECK(backend.unmount_document(doc_id));
    CHECK(!backend.unmount_document(doc_id));
}

TEST_CASE("ui_backend: NativeOverlayBackend conforms to IUIBackend") {
    NativeOverlayBackend native;
    CHECK(native.backend_name() == "native_overlay");
    exercise_backend(native, kSampleDocument, kReloadedDocument);
    CHECK(native.mounted_count() == 0u);
    CHECK(native.last_ime_text() == "abc");
    CHECK(native.pointer_position().x == doctest::Approx(100.0f));
    CHECK(native.notifications().empty());
}

TEST_CASE("ui_backend: RmlUiBackend conforms to IUIBackend and rejects bad hot reload") {
    RmlUiBackend rml;
    CHECK(rml.backend_name() == "rmlui");
    exercise_backend(rml, "<rml><body>Hello</body></rml>", "<rml><body>Updated</body></rml>");
    CHECK(rml.mounted_count() == 0u);
    CHECK(rml.render_bridge().live_count() == 0u);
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

    const RmlGeometryHandle handle = bridge.compile_geometry(verts, indices, 3u);
    REQUIRE(handle.valid());
    CHECK(bridge.live_count() == 1u);

    draw_list.reset();
    CHECK(bridge.render_geometry(handle, Vec2{5.0f, 10.0f}, draw_list, 4u) == 1u);
    REQUIRE(draw_list.count() == 1u);
    const UIDrawQuad& q = draw_list.quads()[0];
    CHECK(q.rect.x == doctest::Approx(15.0f));
    CHECK(q.rect.y == doctest::Approx(30.0f));
    CHECK(q.rect.w == doctest::Approx(100.0f));
    CHECK(q.rect.h == doctest::Approx(50.0f));
    CHECK(q.texture_slot == 3u);
    CHECK(q.layer == 4u);

    CHECK(bridge.release_geometry(handle));
    CHECK(!bridge.release_geometry(handle));
    CHECK(bridge.live_count() == 0u);
    CHECK(bridge.render_geometry(handle, Vec2{0.0f, 0.0f}, draw_list, 0u) == 0u);
}

} // namespace
