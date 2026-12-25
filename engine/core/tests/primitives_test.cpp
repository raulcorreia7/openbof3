#include <engine/core/math/primitives.hpp>

#include <array>
#include <doctest/doctest.h>
#include <limits>

namespace {

TEST_CASE("primitives: Segment2D/3D, Triangle2D/3D, Quad2D/3D, and short names") {
    constexpr Segment2D kS2{{0.0f, 0.0f}, {10.0f, 0.0f}};
    static_assert(kS2.LengthSq() == 100.0f);
    static_assert(kS2.at(0.25f) == Vec2{2.5f, 0.0f});
    static_assert(kS2.ClosestPoint(Vec2{4.0f, 5.0f}) == Vec2{4.0f, 0.0f});
    static_assert(kS2.ClosestPoint(Vec2{-3.0f, 2.0f}) == Vec2{0.0f, 0.0f});
    CHECK(kS2.Length() == doctest::Approx(10.0f));

    constexpr Segment3D kS3{{0.0f, 0.0f, 0.0f}, {0.0f, 3.0f, 4.0f}};
    static_assert(kS3.LengthSq() == 25.0f);
    static_assert(kS3.ClosestPoint(Vec3{2.0f, 6.0f, 8.0f}) == Vec3{0.0f, 3.0f, 4.0f});
    CHECK(kS3.Length() == doctest::Approx(5.0f));

    constexpr Triangle2D kT2{{0.0f, 0.0f}, {4.0f, 0.0f}, {0.0f, 3.0f}};
    static_assert(kT2.Area() == 6.0f);
    CHECK(kT2.Centroid().x == doctest::Approx(4.0f / 3.0f));
    CHECK(kT2.Centroid().y == doctest::Approx(1.0f));

    const Triangle3D t3{{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}};
    CHECK(t3.Area() == doctest::Approx(2.0f));
    CHECK(t3.Normal() == Vec3{0.0f, 0.0f, 1.0f});

    constexpr Quad2D kQ2{{{{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 2.0f}, {0.0f, 2.0f}}}};
    constexpr auto kQ2Tris = kQ2.ToTriangles(QuadOrder::LoopCCW);
    static_assert(kQ2Tris[0].Area() == 2.0f && kQ2Tris[1].Area() == 2.0f);

    const Quad3D q3{{{{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 0.0f}, {0.0f, 2.0f, 0.0f}}}};
    const auto q3_tris = q3.ToTriangles(QuadOrder::Strip);
    CHECK(q3_tris[0].Area() == doctest::Approx(2.0f));
    CHECK(q3_tris[1].Area() == doctest::Approx(2.0f));

    std::array<u32, 6> indices{};
    CHECK(FillQuadIndices<u32>(indices, 1u, 0u, QuadOrder::LoopCCW) == 6u);
    CHECK(indices == std::array<u32, 6>{0u, 1u, 2u, 0u, 2u, 3u});
    CHECK(FullscreenTriangle().size() == 3u);

    const Rect r{1.0f, 2.0f, 3.0f, 4.0f};
    CHECK(r.w == doctest::Approx(3.0f));
}

TEST_CASE("primitives: ray intersections with bounds, plane, and triangle") {
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const Bounds box{Vec3{-1.0f}, Vec3{1.0f}};
    const auto hit_box = IntersectRayBounds(Ray{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, box);
    REQUIRE(hit_box.has_value());
    CHECK(*hit_box == doctest::Approx(4.0f));

    const Plane floor{Vec3{0.0f, 1.0f, 0.0f}, 0.0f};
    const auto hit_plane = IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, floor);
    REQUIRE(hit_plane.has_value());
    CHECK(*hit_plane == doctest::Approx(5.0f));
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, floor).has_value());
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}}, floor).has_value());
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{nan, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, floor).has_value());

    const Triangle3D tri{Vec3{-1.0f, -1.0f, 0.0f}, Vec3{1.0f, -1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}};
    const auto hit_tri = IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri);
    REQUIRE(hit_tri.has_value());
    CHECK(*hit_tri == doctest::Approx(3.0f));

    // Back-face hit (double-sided).
    const auto hit_back = IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, -4.0f}, Vec3{0.0f, 0.0f, 1.0f}}, tri);
    REQUIRE(hit_back.has_value());
    CHECK(*hit_back == doctest::Approx(4.0f));

    // Miss outside triangle, parallel, and behind ray origin.
    CHECK_FALSE(IntersectRayTriangle(Ray{Vec3{2.0f, 2.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri).has_value());
    CHECK_FALSE(IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, 3.0f}, Vec3{1.0f, 0.0f, 0.0f}}, tri).has_value());
    CHECK_FALSE(IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, -3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri).has_value());
}

} // namespace
