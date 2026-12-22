#include <engine/base/math/primitives.hpp>

#include <array>
#include <doctest/doctest.h>
#include <limits>

namespace {

TEST_CASE("primitives: Segment2D/3D, Triangle2D/3D, Quad2D/3D, and short names") {
    constexpr Segment2D s2{{0.0f, 0.0f}, {10.0f, 0.0f}};
    static_assert(s2.length_sq() == 100.0f);
    static_assert(s2.at(0.25f) == Vec2{2.5f, 0.0f});
    static_assert(s2.closest_point(Vec2{4.0f, 5.0f}) == Vec2{4.0f, 0.0f});
    static_assert(s2.closest_point(Vec2{-3.0f, 2.0f}) == Vec2{0.0f, 0.0f});
    CHECK(s2.length() == doctest::Approx(10.0f));

    constexpr Segment3D s3{{0.0f, 0.0f, 0.0f}, {0.0f, 3.0f, 4.0f}};
    static_assert(s3.length_sq() == 25.0f);
    static_assert(s3.closest_point(Vec3{2.0f, 6.0f, 8.0f}) == Vec3{0.0f, 3.0f, 4.0f});
    CHECK(s3.length() == doctest::Approx(5.0f));

    constexpr Triangle2D t2{{0.0f, 0.0f}, {4.0f, 0.0f}, {0.0f, 3.0f}};
    static_assert(t2.area() == 6.0f);
    CHECK(t2.centroid().x == doctest::Approx(4.0f / 3.0f));
    CHECK(t2.centroid().y == doctest::Approx(1.0f));

    const Triangle3D t3{{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}};
    CHECK(t3.area() == doctest::Approx(2.0f));
    CHECK(t3.normal() == Vec3{0.0f, 0.0f, 1.0f});

    constexpr Quad2D q2{{{{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 2.0f}, {0.0f, 2.0f}}}};
    constexpr auto q2_tris = q2.to_triangles(QuadOrder::LoopCCW);
    static_assert(q2_tris[0].area() == 2.0f && q2_tris[1].area() == 2.0f);

    const Quad3D q3{{{{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 0.0f}, {0.0f, 2.0f, 0.0f}}}};
    const auto q3_tris = q3.to_triangles(QuadOrder::Strip);
    CHECK(q3_tris[0].area() == doctest::Approx(2.0f));
    CHECK(q3_tris[1].area() == doctest::Approx(2.0f));

    std::array<u32, 6> indices{};
    CHECK(fill_quad_indices<u32>(indices, 1u, 0u, QuadOrder::LoopCCW) == 6u);
    CHECK(indices == std::array<u32, 6>{0u, 1u, 2u, 0u, 2u, 3u});
    CHECK(fullscreen_triangle().size() == 3u);

    const Rect r{1.0f, 2.0f, 3.0f, 4.0f};
    const Rect2D r_alias = r;
    CHECK(r_alias == r);
}

TEST_CASE("primitives: ray intersections with bounds, plane, and triangle") {
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const Bounds box{Vec3{-1.0f}, Vec3{1.0f}};
    const auto hit_box = intersect_ray_bounds(Ray{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, box);
    REQUIRE(hit_box.has_value());
    CHECK(*hit_box == doctest::Approx(4.0f));

    const Plane floor{Vec3{0.0f, 1.0f, 0.0f}, 0.0f};
    const auto hit_plane = intersect_ray_plane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, floor);
    REQUIRE(hit_plane.has_value());
    CHECK(*hit_plane == doctest::Approx(5.0f));
    CHECK_FALSE(intersect_ray_plane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, floor).has_value());
    CHECK_FALSE(intersect_ray_plane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}}, floor).has_value());
    CHECK_FALSE(intersect_ray_plane(Ray{Vec3{nan, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, floor).has_value());

    const Triangle3D tri{Vec3{-1.0f, -1.0f, 0.0f}, Vec3{1.0f, -1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}};
    const auto hit_tri = intersect_ray_triangle(Ray{Vec3{0.0f, 0.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri);
    REQUIRE(hit_tri.has_value());
    CHECK(*hit_tri == doctest::Approx(3.0f));

    // Back-face hit (double-sided).
    const auto hit_back = intersect_ray_triangle(Ray{Vec3{0.0f, 0.0f, -4.0f}, Vec3{0.0f, 0.0f, 1.0f}}, tri);
    REQUIRE(hit_back.has_value());
    CHECK(*hit_back == doctest::Approx(4.0f));

    // Miss outside triangle, parallel, and behind ray origin.
    CHECK_FALSE(intersect_ray_triangle(Ray{Vec3{2.0f, 2.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri).has_value());
    CHECK_FALSE(intersect_ray_triangle(Ray{Vec3{0.0f, 0.0f, 3.0f}, Vec3{1.0f, 0.0f, 0.0f}}, tri).has_value());
    CHECK_FALSE(intersect_ray_triangle(Ray{Vec3{0.0f, 0.0f, -3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri).has_value());
}

} // namespace
