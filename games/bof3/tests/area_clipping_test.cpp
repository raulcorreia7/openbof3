#include "area/area_render_internal.hpp"

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::area_render_detail;

constexpr f32 kAspect16By9 = 16.0f / 9.0f;
constexpr f32 kAspect21By9 = 21.0f / 9.0f;
constexpr f32 kAspect32By9 = 32.0f / 9.0f;
constexpr f32 kTestNearZ = 128.0f;
constexpr f32 kTestFarZ = 4096.0f;
constexpr f32 kTestGeomScreen = 160.0f;
constexpr f32 kBaseZStraddle = 200.0f;
constexpr f32 kUvMax = 16.0f;
constexpr usize kAtlasDimPx = 32u;
constexpr usize kRgbaBytesPerPixel = 4u;

FieldCamera MakeForwardCamera(f32 base_z) noexcept {
    FieldCamera cam{};
    cam.target = {0.0f, 0.0f, 0.0f};
    cam.offset = {0.0f, 0.0f, 0.0f};
    cam.base_z = base_z;
    cam.geom_screen = kTestGeomScreen;
    cam.near_z = kTestNearZ;
    cam.far_z = kTestFarZ;
    cam.row0 = {1.0f, 0.0f, 0.0f};
    cam.row1 = {0.0f, 1.0f, 0.0f};
    cam.row2 = {0.0f, 0.0f, 1.0f};
    return cam;
}

FieldMap MakeStraddlingFloorMap() {
    FieldMap area{};
    area.width = 2u;
    area.height = 2u;
    area.atlas_width = static_cast<u32>(kAtlasDimPx);
    area.atlas_height = static_cast<u32>(kAtlasDimPx);
    area.atlas.assign(kAtlasDimPx * kAtlasDimPx * kRgbaBytesPerPixel, static_cast<byte>(0xFFu));
    area.grid = {1u, 1u, 1u, 1u};
    area.corner_heights.assign(4u, {1.5f, 1.5f, 0.0f, 0.0f});
    return area;
}

} // namespace

TEST_CASE("area_clipping clips near-plane straddling quad across ultrawide aspects") {
    constexpr std::array<f32, 3> kAspects = {kAspect16By9, kAspect21By9, kAspect32By9};
    const FieldCamera cam = MakeForwardCamera(kBaseZStraddle);

    // Row 0 has y = 1.5 -> cam_z = 200 - 1.5 * 128 = 8 (behind near_z = 128).
    // Row 1 has y = 0.0 -> cam_z = 200 (in front of near_z = 128).
    const std::array<Vec3, 4> verts{
        Vec3{-1.0f, 1.5f, -0.5f},
        Vec3{1.0f, 1.5f, -0.5f},
        Vec3{-1.0f, 0.0f, 0.5f},
        Vec3{1.0f, 0.0f, 0.5f},
    };
    const std::array<Vec2, 4> uvs{
        Vec2{0.0f, 0.0f},
        Vec2{kUvMax, 0.0f},
        Vec2{0.0f, kUvMax},
        Vec2{kUvMax, kUvMax},
    };

    for (const f32 aspect : kAspects) {
        const ViewportCanvas canvas = MakeViewportCanvas(aspect);
        ProjectedQuad pq{};
        REQUIRE(ProjectQuad(cam, canvas, verts, uvs, pq));
        CHECK(pq.vertex_count == 4u);
        for (usize i = 0u; i < pq.vertex_count; ++i) {
            CHECK(pq.pts[i].visible);
            CHECK(pq.pts[i].cam_z >= cam.near_z);
            CHECK(std::isfinite(pq.pts[i].screen.x));
            CHECK(std::isfinite(pq.pts[i].screen.y));
        }

        sim::RenderFrameOutput frame{};
        std::vector<SemiQuad> semi_quads;
        EmitQuadTriangles(frame, semi_quads, pq, {1.0f, 1.0f, 1.0f, 1.0f}, 1u, 1u, sim::BlendMode::Alpha, false);
        CHECK(frame.triangles.size() == 2u);
        CHECK(semi_quads.empty());
    }
}

TEST_CASE("area_clipping emits 5-vertex pentagon when single corner is behind near plane") {
    const FieldCamera cam = MakeForwardCamera(kBaseZStraddle);
    const ViewportCanvas canvas = MakeViewportCanvas(kAspect21By9);
    // Only vertex 0 (y = 1.5 -> cam_z = 8) is behind near_z = 128.
    const std::array<Vec3, 4> verts{
        Vec3{-1.0f, 1.5f, -0.5f},
        Vec3{1.0f, 0.0f, -0.5f},
        Vec3{-1.0f, 0.0f, 0.5f},
        Vec3{1.0f, 0.0f, 0.5f},
    };
    const std::array<Vec2, 4> uvs{
        Vec2{0.0f, 0.0f},
        Vec2{kUvMax, 0.0f},
        Vec2{0.0f, kUvMax},
        Vec2{kUvMax, kUvMax},
    };

    ProjectedQuad pq{};
    REQUIRE(ProjectQuad(cam, canvas, verts, uvs, pq));
    CHECK(pq.vertex_count == kMaxClippedVertices);

    sim::RenderFrameOutput frame{};
    std::vector<SemiQuad> semi_quads;
    EmitQuadTriangles(frame, semi_quads, pq, {1.0f, 1.0f, 1.0f, 1.0f}, 1u, 1u, sim::BlendMode::Alpha, false);
    CHECK(frame.triangles.size() == kMaxClippedTriangles);
}

TEST_CASE("area_clipping rejects fully behind-near quad and honors ultrawide guard band") {
    const FieldCamera cam = MakeForwardCamera(kBaseZStraddle);
    const ViewportCanvas canvas = MakeViewportCanvas(kAspect32By9);
    const std::array<Vec2, 4> uvs{Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f}, Vec2{0.0f, 1.0f}, Vec2{1.0f, 1.0f}};

    // All four vertices behind near plane (y = 2.0 -> cam_z = -56).
    const std::array<Vec3, 4> behind{
        Vec3{-1.0f, 2.0f, -1.0f},
        Vec3{1.0f, 2.0f, -1.0f},
        Vec3{-1.0f, 2.0f, 1.0f},
        Vec3{1.0f, 2.0f, 1.0f},
    };
    ProjectedQuad pq{};
    CHECK_FALSE(ProjectQuad(cam, canvas, behind, uvs, pq));

    // Quad just past right screen edge (screen.x around 1.05..1.10) stays inside kUltrawideGuardBand (0.15).
    const f32 offset_for_screen_x = (0.55f / canvas.width) * kVirtualCanvasWidthPx * (kBaseZStraddle / kTestGeomScreen);
    FieldCamera edge_cam = cam;
    edge_cam.offset.x = offset_for_screen_x;
    const std::array<Vec3, 4> unit_quad{
        Vec3{-0.02f, 0.0f, -0.02f},
        Vec3{0.02f, 0.0f, -0.02f},
        Vec3{-0.02f, 0.0f, 0.02f},
        Vec3{0.02f, 0.0f, 0.02f},
    };
    CHECK(ProjectQuad(edge_cam, canvas, unit_quad, uvs, pq));
    CHECK(pq.pts[0].screen.x > 1.0f);
    CHECK(pq.pts[0].screen.x < 1.0f + kUltrawideGuardBand);

    // Push far beyond guard band (> 1.5 normalized X) -> culled.
    FieldCamera far_cam = cam;
    far_cam.offset.x = (1.0f / canvas.width) * kVirtualCanvasWidthPx * (kBaseZStraddle / kTestGeomScreen);
    CHECK_FALSE(ProjectQuad(far_cam, canvas, unit_quad, uvs, pq));
}

TEST_CASE("area_clipping AreaRenderer emits clipped triangles at 16:9, 21:9, and 32:9") {
    const FieldMap area = MakeStraddlingFloorMap();
    const FieldCamera cam = MakeForwardCamera(kBaseZStraddle);
    const FieldStory story{};
    for (const f32 aspect : {kAspect16By9, kAspect21By9, kAspect32By9}) {
        sim::RenderFrameOutput frame{};
        AreaRenderer::Render(frame, area, cam, MakeViewportCanvas(aspect), story, 0.0);
        CHECK(!frame.triangles.empty());
    }
}
