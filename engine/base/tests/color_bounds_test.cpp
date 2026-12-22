#include <engine/base/bounds.hpp>
#include <engine/base/color.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <limits>

namespace {

using core::AABB3D;
using core::Color32;
using core::f32;
using core::from_oklab;
using core::Frustum;
using core::intersect_ray_aabb;
using core::intersect_ray_sphere;
using core::kBlack;
using core::kTransparent;
using core::kWhite;
using core::linear_to_srgb;
using core::LinearColor;
using core::mix_linear;
using core::mix_oklab;
using core::Oklab;
using core::Plane3D;
using core::Ray3D;
using core::Rect2D;
using core::Sphere3D;
using core::srgb_to_linear;
using core::to_oklab;
using core::u32;
using core::u8;
using core::Vec2;
using core::Vec3;
using core::Vec4;

TEST_CASE("color: Color32 pack, unpack, and hex constructors") {
    constexpr Color32 c{0x12u, 0x34u, 0x56u, 0x78u};
    constexpr u32 packed = c.pack_rgba8();
    static_assert(packed == 0x78563412u);
    static_assert(Color32::unpack_rgba8(packed) == c);

    constexpr Color32 hex_rgb = Color32::from_hex_rgb(0xFF8040u);
    static_assert(hex_rgb == Color32{0xFFu, 0x80u, 0x40u, 0xFFu});

    constexpr Color32 hex_rgb_a = Color32::from_hex_rgb(0x112233u, 0x99u);
    static_assert(hex_rgb_a == Color32{0x11u, 0x22u, 0x33u, 0x99u});

    constexpr Color32 hex_rgba = Color32::from_hex_rgba(0x11223344u);
    static_assert(hex_rgba == Color32{0x11u, 0x22u, 0x33u, 0x44u});

    CHECK(packed == 0x78563412u);
    CHECK(Color32::unpack_rgba8(packed) == c);
    CHECK(hex_rgb == Color32{0xFFu, 0x80u, 0x40u, 0xFFu});
    CHECK(hex_rgba == Color32{0x11u, 0x22u, 0x33u, 0x44u});
}

TEST_CASE("color: IEC 61966-2-1 sRGB transfer curves and LinearColor conversions") {
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const f32 inf = std::numeric_limits<f32>::infinity();

    CHECK(srgb_to_linear(0.0f) == doctest::Approx(0.0f));
    CHECK(srgb_to_linear(1.0f) == doctest::Approx(1.0f));
    CHECK(srgb_to_linear(0.04045f) == doctest::Approx(0.04045f / 12.92f).epsilon(1e-5f));
    CHECK(srgb_to_linear(0.5f) == doctest::Approx(0.21404114f).epsilon(1e-5f));
    CHECK(srgb_to_linear(-0.5f) == 0.0f);
    CHECK(srgb_to_linear(2.0f) == 1.0f);
    CHECK(srgb_to_linear(nan) == 0.0f);
    CHECK(srgb_to_linear(inf) == 1.0f);

    CHECK(linear_to_srgb(0.0f) == doctest::Approx(0.0f));
    CHECK(linear_to_srgb(1.0f) == doctest::Approx(1.0f));
    CHECK(linear_to_srgb(0.0031308f) == doctest::Approx(0.0031308f * 12.92f).epsilon(1e-5f));
    CHECK(linear_to_srgb(0.21404114f) == doctest::Approx(0.5f).epsilon(1e-5f));
    CHECK(linear_to_srgb(nan) == 0.0f);
    CHECK(linear_to_srgb(-1.0f) == 0.0f);
    CHECK(linear_to_srgb(3.0f) == 1.0f);

    for (u32 i = 0u; i <= 255u; ++i) {
        const auto v = static_cast<u8>(i);
        const Color32 src{v, static_cast<u8>(255u - v), v, v};
        const Color32 round = LinearColor::from_color32(src).to_color32();
        CHECK(round == src);
    }

    constexpr LinearColor c{0.8f, 0.4f, 0.2f, 0.5f};
    static_assert(c.premultiply() == LinearColor{0.4f, 0.2f, 0.1f, 0.5f});
    static_assert(LinearColor::from_vec4(c.to_vec4()) == c);
    static_assert(kWhite == LinearColor{1.0f, 1.0f, 1.0f, 1.0f});
    static_assert(kBlack == LinearColor{0.0f, 0.0f, 0.0f, 1.0f});
    static_assert(kTransparent == LinearColor{0.0f, 0.0f, 0.0f, 0.0f});
    CHECK(c.to_vec4() == Vec4{0.8f, 0.4f, 0.2f, 0.5f});
}

TEST_CASE("color: Oklab round-trip, clamping, and perceptual mixing") {
    const Oklab ok_white = to_oklab(kWhite);
    CHECK(ok_white.L == doctest::Approx(1.0f).epsilon(1e-4f));
    CHECK(ok_white.a == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(ok_white.b == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(ok_white.alpha == doctest::Approx(1.0f));

    const Oklab ok_black = to_oklab(kBlack);
    CHECK(ok_black.L == doctest::Approx(0.0f).epsilon(1e-5f));

    const LinearColor samples[]{
        LinearColor{1.0f, 0.0f, 0.0f, 1.0f},
        LinearColor{0.0f, 1.0f, 0.0f, 0.75f},
        LinearColor{0.0f, 0.0f, 1.0f, 0.5f},
        LinearColor{0.65f, 0.25f, 0.85f, 0.9f},
    };
    for (const LinearColor& s : samples) {
        const LinearColor r = from_oklab(to_oklab(s));
        CHECK(r.r == doctest::Approx(s.r).epsilon(1e-4f));
        CHECK(r.g == doctest::Approx(s.g).epsilon(1e-4f));
        CHECK(r.b == doctest::Approx(s.b).epsilon(1e-4f));
        CHECK(r.a == doctest::Approx(s.a).epsilon(1e-5f));
    }

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const LinearColor from_nan = from_oklab(Oklab{nan, 0.1f, -0.1f, nan});
    CHECK(from_nan == LinearColor{0.0f, 0.0f, 0.0f, 0.0f});

    // Out-of-gamut Oklab clamps cleanly into [0, 1].
    const LinearColor clamped = from_oklab(Oklab{0.8f, 0.9f, -0.9f, 1.5f});
    CHECK(clamped.r >= 0.0f);
    CHECK(clamped.r <= 1.0f);
    CHECK(clamped.g >= 0.0f);
    CHECK(clamped.g <= 1.0f);
    CHECK(clamped.b >= 0.0f);
    CHECK(clamped.b <= 1.0f);
    CHECK(clamped.a == 1.0f);

    const LinearColor red{1.0f, 0.0f, 0.0f, 1.0f};
    const LinearColor cyan{0.0f, 1.0f, 1.0f, 1.0f};
    const LinearColor mid_lin = mix_linear(red, cyan, 0.5f);
    const LinearColor mid_ok = mix_oklab(red, cyan, 0.5f);
    CHECK(to_oklab(mid_ok).L == doctest::Approx(0.5f * (to_oklab(red).L + to_oklab(cyan).L)).epsilon(1e-3f));
    CHECK(std::fabs(mid_ok.r - mid_lin.r) + std::fabs(mid_ok.g - mid_lin.g) + std::fabs(mid_ok.b - mid_lin.b) > 0.05f);
}

TEST_CASE("bounds: Rect2D geometry operations") {
    constexpr Rect2D empty{};
    static_assert(empty.empty());
    static_assert(!empty.contains(Vec2{0.0f, 0.0f}));

    constexpr Rect2D a{10.0f, 20.0f, 30.0f, 40.0f};
    constexpr Rect2D b{25.0f, 40.0f, 30.0f, 40.0f};
    constexpr Rect2D c{100.0f, 100.0f, 10.0f, 10.0f};

    static_assert(!a.empty());
    static_assert(a.right() == 40.0f);
    static_assert(a.bottom() == 60.0f);
    static_assert(a.center() == Vec2{25.0f, 40.0f});
    static_assert(a.contains(Vec2{10.0f, 20.0f}));
    static_assert(a.contains(Vec2{40.0f, 60.0f}));
    static_assert(!a.contains(Vec2{9.9f, 20.0f}));

    static_assert(a.intersects(b));
    static_assert(!a.intersects(c));
    static_assert(a.intersection(b) == Rect2D{25.0f, 40.0f, 15.0f, 20.0f});
    static_assert(a.intersection(c).empty());
    static_assert(a.union_with(b) == Rect2D{10.0f, 20.0f, 45.0f, 60.0f});
    static_assert(empty.union_with(a) == a);
    static_assert(a.inset(5.0f) == Rect2D{15.0f, 25.0f, 20.0f, 30.0f});
    static_assert(a.inset(100.0f) == Rect2D{25.0f, 40.0f, 0.0f, 0.0f});

    CHECK(a.intersection(b) == Rect2D{25.0f, 40.0f, 15.0f, 20.0f});
}

TEST_CASE("bounds: AABB3D and Sphere3D operations") {
    AABB3D box;
    CHECK(!box.valid());
    CHECK(!box.contains(Vec3{0.0f}));

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    box.expand(Vec3{nan, nan, nan});
    CHECK(!box.valid());

    box.expand(Vec3{-1.0f, -2.0f, -3.0f});
    box.expand(Vec3{3.0f, 2.0f, 1.0f});
    REQUIRE(box.valid());
    CHECK(box.center() == Vec3{1.0f, 0.0f, -1.0f});
    CHECK(box.extents() == Vec3{2.0f, 2.0f, 2.0f});
    CHECK(box.contains(Vec3{1.0f, 0.0f, -1.0f}));
    CHECK(!box.contains(Vec3{3.1f, 0.0f, -1.0f}));

    AABB3D other{Vec3{2.0f, 1.0f, 0.0f}, Vec3{5.0f, 4.0f, 3.0f}};
    CHECK(box.intersects(other));
    box.expand(other);
    CHECK(box.max == Vec3{5.0f, 4.0f, 3.0f});

    const AABB3D far_box{Vec3{10.0f, 10.0f, 10.0f}, Vec3{12.0f, 12.0f, 12.0f}};
    CHECK(!box.intersects(far_box));

    constexpr Sphere3D s1{Vec3{0.0f, 0.0f, 0.0f}, 2.0f};
    constexpr Sphere3D s2{Vec3{3.5f, 0.0f, 0.0f}, 2.0f};
    constexpr Sphere3D s3{Vec3{10.0f, 0.0f, 0.0f}, 1.0f};
    static_assert(s1.contains(Vec3{1.0f, 1.0f, 1.0f}));
    static_assert(!s1.contains(Vec3{2.1f, 0.0f, 0.0f}));
    static_assert(s1.intersects(s2));
    static_assert(!s1.intersects(s3));

    CHECK(s1.intersects(AABB3D{Vec3{2.0f, -1.0f, -1.0f}, Vec3{4.0f, 1.0f, 1.0f}}));
    CHECK(!s1.intersects(AABB3D{Vec3{2.1f, -1.0f, -1.0f}, Vec3{4.0f, 1.0f, 1.0f}}));
    CHECK(!Sphere3D{Vec3{0.0f}, -1.0f}.contains(Vec3{0.0f}));
}

TEST_CASE("bounds: Ray3D, Plane3D, Frustum, and ray intersections") {
    constexpr Ray3D ray{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}};
    static_assert(ray.at(3.0f) == Vec3{0.0f, 0.0f, 2.0f});

    constexpr Plane3D plane{Vec3{0.0f, 1.0f, 0.0f}, -2.0f};
    static_assert(plane.signed_distance(Vec3{0.0f, 5.0f, 0.0f}) == 3.0f);
    static_assert(plane.signed_distance(Vec3{0.0f, 1.0f, 0.0f}) == -1.0f);

    // Axis-aligned unit cube frustum [-1, 1]^3 with inward normals.
    constexpr Frustum frustum{{
        Plane3D{Vec3{1.0f, 0.0f, 0.0f}, 1.0f},
        Plane3D{Vec3{-1.0f, 0.0f, 0.0f}, 1.0f},
        Plane3D{Vec3{0.0f, 1.0f, 0.0f}, 1.0f},
        Plane3D{Vec3{0.0f, -1.0f, 0.0f}, 1.0f},
        Plane3D{Vec3{0.0f, 0.0f, 1.0f}, 1.0f},
        Plane3D{Vec3{0.0f, 0.0f, -1.0f}, 1.0f},
    }};
    static_assert(frustum.contains(Vec3{0.0f, 0.0f, 0.0f}));
    static_assert(!frustum.contains(Vec3{1.5f, 0.0f, 0.0f}));
    static_assert(frustum.intersects(Sphere3D{Vec3{1.5f, 0.0f, 0.0f}, 0.6f}));
    static_assert(!frustum.intersects(Sphere3D{Vec3{1.5f, 0.0f, 0.0f}, 0.4f}));
    static_assert(frustum.intersects(AABB3D{Vec3{0.5f, 0.5f, 0.5f}, Vec3{3.0f, 3.0f, 3.0f}}));
    static_assert(!frustum.intersects(AABB3D{Vec3{1.1f, 0.0f, 0.0f}, Vec3{2.0f, 1.0f, 1.0f}}));

    const AABB3D unit_box{Vec3{-1.0f}, Vec3{1.0f}};
    const auto hit_box = intersect_ray_aabb(ray, unit_box);
    REQUIRE(hit_box.has_value());
    CHECK(*hit_box == doctest::Approx(4.0f));
    CHECK(intersect_ray_aabb(Ray3D{Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, unit_box).value_or(-1.0f) ==
          doctest::Approx(0.0f));
    CHECK(!intersect_ray_aabb(Ray3D{Vec3{0.0f, 2.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, unit_box).has_value());
    CHECK(!intersect_ray_aabb(Ray3D{Vec3{0.0f}, Vec3{0.0f}}, unit_box).has_value());

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    CHECK(!intersect_ray_aabb(Ray3D{Vec3{0.0f}, Vec3{nan, 0.0f, 0.0f}}, unit_box).has_value());

    const Sphere3D unit_sphere{Vec3{0.0f}, 1.0f};
    const auto hit_sphere = intersect_ray_sphere(ray, unit_sphere);
    REQUIRE(hit_sphere.has_value());
    CHECK(*hit_sphere == doctest::Approx(4.0f));
    const auto from_inside = intersect_ray_sphere(Ray3D{Vec3{0.0f}, Vec3{0.0f, 0.0f, -1.0f}}, unit_sphere);
    REQUIRE(from_inside.has_value());
    CHECK(*from_inside == doctest::Approx(1.0f));
    CHECK(!intersect_ray_sphere(Ray3D{Vec3{0.0f, 2.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, unit_sphere).has_value());
    CHECK(!intersect_ray_sphere(Ray3D{Vec3{0.0f}, Vec3{0.0f}}, unit_sphere).has_value());
    CHECK(!intersect_ray_sphere(Ray3D{Vec3{0.0f}, Vec3{nan, 0.0f, 0.0f}}, unit_sphere).has_value());
}

} // namespace
