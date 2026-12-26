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

} // namespace
