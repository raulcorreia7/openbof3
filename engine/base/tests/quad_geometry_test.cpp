#include <engine/base/quad_geometry.hpp>

#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using core::AppendQuadTriangles;
using core::FillQuadIndices;
using core::FullscreenTriangle;
using core::kQuadTriangleIndexCount;
using core::kQuadVertexCount;
using core::MutSpan;
using core::QuadOrder;
using core::QuadToTriangles;
using core::QuadTriangleIndices;
using core::u16;
using core::u32;
using core::usize;

TEST_CASE("quad_geometry: triangle index orders") {
    constexpr auto kLoop = QuadTriangleIndices(QuadOrder::LoopCCW);
    constexpr auto kDef = QuadTriangleIndices();
    constexpr auto kStrip = QuadTriangleIndices(QuadOrder::Strip);

    static_assert(kQuadVertexCount == 4u);
    static_assert(kQuadTriangleIndexCount == 6u);
    static_assert(kLoop == kDef);
    static_assert(kLoop == std::array<u16, 6u>{0u, 1u, 2u, 0u, 2u, 3u});
    static_assert(kStrip == std::array<u16, 6u>{0u, 1u, 2u, 2u, 1u, 3u});

    CHECK(kLoop == std::array<u16, 6u>{0u, 1u, 2u, 0u, 2u, 3u});
    CHECK(kStrip == std::array<u16, 6u>{0u, 1u, 2u, 2u, 1u, 3u});
}

TEST_CASE("quad_geometry: quad_to_triangles and append_quad_triangles") {
    constexpr std::array<int, kQuadVertexCount> kQuad{10, 20, 30, 40};
    constexpr auto kLoopTris = QuadToTriangles(kQuad, QuadOrder::LoopCCW);
    constexpr auto kStripTris = QuadToTriangles(kQuad, QuadOrder::Strip);

    static_assert(kLoopTris == std::array<int, 6u>{10, 20, 30, 10, 30, 40});
    static_assert(kStripTris == std::array<int, 6u>{10, 20, 30, 30, 20, 40});

    std::vector<int> out;
    out.reserve(12u);
    AppendQuadTriangles(out, kQuad, QuadOrder::LoopCCW);
    AppendQuadTriangles(out, kQuad, QuadOrder::Strip);
    REQUIRE(out.size() == 12u);
    CHECK(out[0] == 10);
    CHECK(out[1] == 20);
    CHECK(out[2] == 30);
    CHECK(out[3] == 10);
    CHECK(out[4] == 30);
    CHECK(out[5] == 40);
    CHECK(out[6] == 10);
    CHECK(out[7] == 20);
    CHECK(out[8] == 30);
    CHECK(out[9] == 30);
    CHECK(out[10] == 20);
    CHECK(out[11] == 40);
}

TEST_CASE("quad_geometry: fill_quad_indices u16 and u32 with guards") {
    std::array<u16, 12u> buf16{};
    CHECK(FillQuadIndices(MutSpan<u16>{buf16}, 0u) == 0u);
    CHECK(FillQuadIndices(MutSpan<u16>{buf16}.first(11u), 2u) == 0u);
    CHECK(FillQuadIndices(MutSpan<u16>{buf16}, std::numeric_limits<usize>::max()) == 0u);

    const usize written16 = FillQuadIndices(MutSpan<u16>{buf16}, 2u, u16{4}, QuadOrder::LoopCCW);
    REQUIRE(written16 == 12u);
    CHECK(buf16 == std::array<u16, 12u>{4u, 5u, 6u, 4u, 6u, 7u, 8u, 9u, 10u, 8u, 10u, 11u});

    // Exact boundary fits in u16 max (65532..65535); one more quad overflows.
    std::array<u16, 12u> edge16{};
    CHECK(FillQuadIndices(MutSpan<u16>{edge16}, 1u, u16{65532}, QuadOrder::Strip) == 6u);
    CHECK(edge16[0] == 65532u);
    CHECK(edge16[1] == 65533u);
    CHECK(edge16[2] == 65534u);
    CHECK(edge16[3] == 65534u);
    CHECK(edge16[4] == 65533u);
    CHECK(edge16[5] == 65535u);
    CHECK(FillQuadIndices(MutSpan<u16>{edge16}, 1u, u16{65533}) == 0u);
    CHECK(FillQuadIndices(MutSpan<u16>{edge16}, 2u, u16{65532}) == 0u);

    std::array<u32, 12u> buf32{};
    const u32 high_base = 100000u;
    const usize written32 = FillQuadIndices(MutSpan<u32>{buf32}, 2u, high_base, QuadOrder::Strip);
    REQUIRE(written32 == 12u);
    CHECK(buf32 == std::array<u32, 12u>{100000u, 100001u, 100002u, 100002u, 100001u, 100003u, 100004u, 100005u, 100006u,
                                        100006u, 100005u, 100007u});
    CHECK(FillQuadIndices(MutSpan<u32>{buf32}, 1u, std::numeric_limits<u32>::max() - 2u) == 0u);
    CHECK(FillQuadIndices(MutSpan<u32>{buf32}, 2u, std::numeric_limits<u32>::max() - 3u) == 0u);
}

TEST_CASE("quad_geometry: fullscreen_triangle") {
    constexpr auto kTri = FullscreenTriangle();
    static_assert(kTri.size() == 3u);
    static_assert(kTri[0].x == 0.0f && kTri[0].y == 0.0f && kTri[0].u == 0.0f && kTri[0].v == 0.0f);
    static_assert(kTri[1].x == 2.0f && kTri[1].y == 0.0f && kTri[1].u == 2.0f && kTri[1].v == 0.0f);
    static_assert(kTri[2].x == 0.0f && kTri[2].y == 2.0f && kTri[2].u == 0.0f && kTri[2].v == 2.0f);
    CHECK(kTri[0].x == doctest::Approx(0.0f));
    CHECK(kTri[1].x == doctest::Approx(2.0f));
    CHECK(kTri[2].y == doctest::Approx(2.0f));
}

} // namespace
