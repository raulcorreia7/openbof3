#include <engine/client/ui/rml_backend.hpp>
#include <engine/sim/host_bridge.hpp>

#include <doctest/doctest.h>

namespace {

constexpr const char* kFlexboxDocument = R"rml(
<rml>
<head>
  <style>
    body {
      display: flex;
      flex-direction: column;
      width: 100%;
      height: 100%;
      background-color: #101828;
    }
    .panel {
      display: flex;
      flex-direction: row;
      width: 320px;
      height: 96px;
      background-color: #204080;
      border-width: 2px;
      border-color: #ffffff;
    }
    .label {
      font-family: sans-serif;
      font-size: 16px;
      color: #ffffff;
    }
  </style>
</head>
<body>
  <div class="panel">
    <p class="label">Engine HUD Status</p>
  </div>
</body>
</rml>
)rml";

TEST_CASE("rml_backend: RmlUi 6.3 initializes, lays out Flexbox RML, emits geometry, resizes, and shuts down") {
    REQUIRE(client::RmlUiHost::IsAvailable());

    client::RmlUiHost host;
    REQUIRE(host.Initialize(1280, 720, "test_hud"));
    CHECK(host.IsInitialized());
    CHECK(host.MeasureTextWidth("Engine HUD Status", 16) > 0);

    REQUIRE(host.LoadDocumentFromMemory(kFlexboxDocument));

    client::RmlFrameOutput frame{};
    host.AdvanceClock(1.0 / 60.0);
    host.UpdateAndRender(frame);

    CHECK(!frame.commands.empty());
    CHECK(!frame.vertices.empty());
    CHECK(!frame.indices.empty());
    CHECK(frame.compiled_geometry_count > 0u);

    sim::RenderFrameOutput render_out{};
    client::EmitRmlFrameQuads(frame, 1280, 720, 900u, render_out);
    REQUIRE(!render_out.triangles.empty());
    CHECK(render_out.triangles.front().layer == 900u);
    CHECK(render_out.triangles.front().has_vertex_colors);
    for (const sim::RenderTriangle& tri : render_out.triangles) {
        CHECK(tri.a.x >= -0.01f);
        CHECK(tri.a.x <= 1.01f);
        CHECK(tri.a.y >= -0.01f);
        CHECK(tri.a.y <= 1.01f);
    }

    host.Resize(1920, 1080);
    host.AdvanceClock(1.0 / 60.0);
    host.UpdateAndRender(frame);
    CHECK(!frame.commands.empty());

    host.UnloadAllDocuments();
    host.Shutdown();
    CHECK_FALSE(host.IsInitialized());
}

TEST_CASE("rml_backend: VFS RmlFileLoader resolves relative linked stylesheets via LoadDocument") {
    REQUIRE(client::RmlUiHost::IsAvailable());

    struct VirtualTree {
        bool read_css = false;
    } tree{};

    const client::RmlFileLoader loader{
        .ctx = &tree,
        .read = [](void* ctx, core::StrView path, core::Str& out) -> bool {
            auto* state = static_cast<VirtualTree*>(ctx);
            if (path == "ui/screens/hud.rml") {
                out =
                    R"rml(<rml><head><link type="text/rcss" href="../styles/theme.rcss" /></head><body><div class="box">VFS HUD</div></body></rml>)rml";
                return true;
            }
            if (path == "ui/styles/theme.rcss") {
                state->read_css = true;
                out = "body { display: flex; width: 100%; height: 100%; font-family: sans-serif; } "
                      ".box { display: block; width: 240px; height: 64px; background-color: #3060a0; }";
                return true;
            }
            return false;
        },
    };

    client::RmlUiHost host;
    host.SetFileLoader(loader);
    REQUIRE(host.Initialize(1280, 720, "vfs_hud"));
    REQUIRE(host.LoadDocument("ui/screens/hud.rml"));
    CHECK(tree.read_css);

    client::RmlFrameOutput frame{};
    host.UpdateAndRender(frame);
    CHECK(!frame.commands.empty());
    host.Shutdown();
}

TEST_CASE("rml_backend: multi-instance lifecycle survives staggered teardown without UAF") {
    REQUIRE(client::RmlUiHost::IsAvailable());
    CHECK(client::RmlUiHost::ActiveHostCount() == 0u);

    auto host_a = std::make_unique<client::RmlUiHost>();
    auto host_b = std::make_unique<client::RmlUiHost>();
    REQUIRE(host_a->Initialize(800, 600, "shared_ctx"));
    REQUIRE(host_b->Initialize(1024, 768, "shared_ctx"));
    CHECK(client::RmlUiHost::ActiveHostCount() == 2u);

    REQUIRE(host_a->LoadDocumentFromMemory(kFlexboxDocument));
    REQUIRE(host_b->LoadDocumentFromMemory(kFlexboxDocument));

    client::RmlFrameOutput frame_a{};
    client::RmlFrameOutput frame_b{};
    host_a->UpdateAndRender(frame_a);
    host_b->UpdateAndRender(frame_b);
    CHECK(!frame_a.commands.empty());
    CHECK(!frame_b.commands.empty());

    // Destroy host A first; global RmlUi runtime must stay alive for host B.
    host_a.reset();
    CHECK(client::RmlUiHost::ActiveHostCount() == 1u);
    CHECK(host_b->IsInitialized());

    host_b->AdvanceClock(1.0 / 60.0);
    host_b->UpdateAndRender(frame_b);
    CHECK(!frame_b.commands.empty());
    CHECK(!frame_b.textures.empty());

    host_b.reset();
    CHECK(client::RmlUiHost::ActiveHostCount() == 0u);

    // Re-initializing after refcount hits zero must cleanly re-bootstrap RmlUi.
    client::RmlUiHost host_c;
    REQUIRE(host_c.Initialize(640, 480, "reinit_ctx"));
    CHECK(client::RmlUiHost::ActiveHostCount() == 1u);
    REQUIRE(host_c.LoadDocumentFromMemory(kFlexboxDocument));
    client::RmlFrameOutput frame_c{};
    host_c.UpdateAndRender(frame_c);
    CHECK(!frame_c.commands.empty());
    host_c.Shutdown();
    CHECK(client::RmlUiHost::ActiveHostCount() == 0u);
}

TEST_CASE("rml_backend: glyph atlas textures, UVs, premultiplied alpha, scissor clipping, and >60Hz caching") {
    REQUIRE(client::RmlUiHost::IsAvailable());

    constexpr const char* kClippedDoc = R"rml(
<rml>
<head>
  <style>
    body { display: block; width: 400px; height: 200px; margin: 0; }
    .clip {
      display: block;
      width: 120px;
      height: 40px;
      overflow: hidden;
      background-color: #204080;
    }
    .txt {
      font-family: sans-serif;
      font-size: 16px;
      color: #ffcc88;
    }
  </style>
</head>
<body>
  <div class="clip"><p class="txt">Real Glyph Atlas Text</p></div>
</body>
</rml>
)rml";

    client::RmlUiHost host;
    REQUIRE(host.Initialize(400, 200, "glyph_scissor_ctx"));
    REQUIRE(host.LoadDocumentFromMemory(kClippedDoc));

    client::RmlFrameOutput frame{};
    host.UpdateAndRender(frame);
    REQUIRE(!frame.commands.empty());
    REQUIRE(!frame.textures.empty());

    bool found_glyph_cmd = false;
    bool found_scissor_cmd = false;
    for (const client::RmlDrawCommand& cmd : frame.commands) {
        CHECK(cmd.blend_state == rhi::BlendState::PremultipliedAlpha);
        if (cmd.scissor.enabled) {
            found_scissor_cmd = true;
        }
        if (cmd.texture_id != 0u) {
            const client::RmlTexture* tex = frame.FindTexture(cmd.texture_id);
            REQUIRE(tex != nullptr);
            CHECK(tex->width > 1);
            CHECK(tex->height > 1);
            CHECK(tex->rgba.size() ==
                  static_cast<core::usize>(tex->width) * static_cast<core::usize>(tex->height) * 4u);
            // Verify non-uniform coverage (both transparent and opaque glyph pixels present).
            bool has_zero_alpha = false;
            bool has_nonzero_alpha = false;
            for (core::usize i = 3u; i < tex->rgba.size(); i += 4u) {
                if (tex->rgba[i] == 0u) has_zero_alpha = true;
                if (tex->rgba[i] > 0u) has_nonzero_alpha = true;
            }
            CHECK(has_zero_alpha);
            CHECK(has_nonzero_alpha);
            // Verify sub-atlas UVs are strictly inside (0, 1) rather than full 1x1 box UVs.
            bool has_subrect_uv = false;
            for (core::usize vi = 0u; vi < cmd.vertex_count; ++vi) {
                const client::RmlVertex& v = frame.vertices[cmd.vertex_offset + vi];
                if (v.u > 0.0f && v.u < 1.0f && v.v > 0.0f && v.v < 1.0f) {
                    has_subrect_uv = true;
                    break;
                }
            }
            CHECK(has_subrect_uv);
            found_glyph_cmd = true;
        }
    }
    CHECK(found_glyph_cmd);
    CHECK(found_scissor_cmd);

    // Verify EmitRmlFrameQuads preserves textures, texel UVs, and clips vertices strictly inside scissor bounds.
    client::RmlFrameOutput synthetic{};
    synthetic.textures.push_back(client::RmlTexture{
        .id = 7u,
        .width = 64,
        .height = 32,
        .revision = 1u,
        .rgba = std::vector<core::u8>(64u * 32u * 4u, 255u),
    });
    synthetic.vertices = {
        client::RmlVertex{.x = 0.0f, .y = 0.0f, .u = 0.0f, .v = 0.0f, .r = 128u, .g = 64u, .b = 32u, .a = 128u},
        client::RmlVertex{.x = 200.0f, .y = 0.0f, .u = 1.0f, .v = 0.0f, .r = 128u, .g = 64u, .b = 32u, .a = 128u},
        client::RmlVertex{.x = 200.0f, .y = 100.0f, .u = 1.0f, .v = 1.0f, .r = 128u, .g = 64u, .b = 32u, .a = 128u},
        client::RmlVertex{.x = 0.0f, .y = 100.0f, .u = 0.0f, .v = 1.0f, .r = 128u, .g = 64u, .b = 32u, .a = 128u},
    };
    synthetic.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    synthetic.commands.push_back(client::RmlDrawCommand{
        .geometry_id = 1u,
        .texture_id = 7u,
        .scissor = client::RmlScissorRect{.x = 50, .y = 25, .width = 100, .height = 50, .enabled = true},
        .blend_state = rhi::BlendState::PremultipliedAlpha,
        .vertex_offset = 0u,
        .vertex_count = 4u,
        .index_offset = 0u,
        .index_count = 6u,
    });
    sim::RenderFrameOutput clipped_out{};
    client::EmitRmlFrameQuads(synthetic, 200, 100, 900u, clipped_out);
    REQUIRE(clipped_out.images.size() == 1u);
    REQUIRE(!clipped_out.triangles.empty());
    for (const sim::RenderTriangle& tri : clipped_out.triangles) {
        CHECK(tri.texture == 1u);
        for (const core::Vec2& pt : {tri.a, tri.b, tri.c}) {
            CHECK(pt.x >= 0.25f - 1e-4f);
            CHECK(pt.x <= 0.75f + 1e-4f);
            CHECK(pt.y >= 0.25f - 1e-4f);
            CHECK(pt.y <= 0.75f + 1e-4f);
        }
        for (const core::Vec2& uv : {tri.uv_a, tri.uv_b, tri.uv_c}) {
            CHECK(uv.x >= 16.0f - 1e-3f);
            CHECK(uv.x <= 48.0f + 1e-3f);
            CHECK(uv.y >= 8.0f - 1e-3f);
            CHECK(uv.y <= 24.0f + 1e-3f);
        }
        // Premultiplied (128, 64, 32, 128) unpremultiplies to ~(1.0, 0.5, 0.25, 0.502).
        CHECK(tri.rgba.x == doctest::Approx(1.0f).epsilon(0.02f));
        CHECK(tri.rgba.y == doctest::Approx(0.5f).epsilon(0.02f));
        CHECK(tri.rgba.z == doctest::Approx(0.25f).epsilon(0.02f));
        CHECK(tri.rgba.w == doctest::Approx(128.0f / 255.0f).epsilon(0.02f));
    }

    // Verify >60 Hz interpolated frame cache hit + invalidation on resize, focus, and content generation.
    client::RmlFrameOutput cache{};
    sim::RenderFrameOutput out_a{};
    CHECK_FALSE(client::EmitRmlOverlayFrame(host, cache, 400, 200, true, 900u, out_a));
    CHECK(!out_a.triangles.empty());

    sim::RenderFrameOutput out_b{};
    CHECK(client::EmitRmlOverlayFrame(host, cache, 400, 200, true, 900u, out_b));
    CHECK(out_b.triangles.size() == out_a.triangles.size());

    // Focus change invalidates cached draw list.
    sim::RenderFrameOutput out_focus{};
    CHECK_FALSE(client::EmitRmlOverlayFrame(host, cache, 400, 200, false, 900u, out_focus));
    CHECK(client::EmitRmlOverlayFrame(host, cache, 400, 200, false, 900u, out_focus));

    // Resize invalidates cached draw list.
    sim::RenderFrameOutput out_resize{};
    CHECK_FALSE(client::EmitRmlOverlayFrame(host, cache, 800, 400, false, 900u, out_resize));

    // Content generation bump invalidates cached draw list.
    host.MarkContentDirty();
    sim::RenderFrameOutput out_dirty{};
    CHECK_FALSE(client::EmitRmlOverlayFrame(host, cache, 800, 400, false, 900u, out_dirty));
    host.Shutdown();
}

} // namespace
