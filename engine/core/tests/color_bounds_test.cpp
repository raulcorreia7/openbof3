#include <engine/core/bounds.hpp>
#include <engine/core/color.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <limits>

namespace {

using core::Color32;
using core::f32;
using core::FromOklab;
using core::Frustum;
using core::IntersectRayAabb;
using core::IntersectRaySphere;
using core::kBlack;
using core::kTransparent;
using core::kWhite;
using core::LinearColor;
using core::LinearToSrgb;
using core::MixLinear;
using core::Oklab;
using core::SrgbToLinear;
using core::ToOklab;
using core::u32;
using core::u8;
using core::Vec2;
using core::Vec3;
using core::Vec4;

TEST_CASE("color: Color32 pack, unpack, and hex constructors") {
    constexpr Color32 kC{0x12u, 0x34u, 0x56u, 0x78u};
    constexpr u32 kPacked = kC.PackRgba8();
    static_assert(kPacked == 0x78563412u);
    static_assert(Color32::UnpackRgba8(kPacked) == kC);

    constexpr Color32 kHexRgb = Color32::FromHexRgb(0xFF8040u);
    static_assert(kHexRgb == Color32{0xFFu, 0x80u, 0x40u, 0xFFu});

    constexpr Color32 kHexRgbA = Color32::FromHexRgb(0x112233u, 0x99u);
    static_assert(kHexRgbA == Color32{0x11u, 0x22u, 0x33u, 0x99u});

    constexpr Color32 kHexRgba = Color32::FromHexRgba(0x11223344u);
    static_assert(kHexRgba == Color32{0x11u, 0x22u, 0x33u, 0x44u});
}

TEST_CASE("color: IEC 61966-2-1 sRGB transfer curves and LinearColor conversions") {
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const f32 inf = std::numeric_limits<f32>::infinity();

    CHECK(SrgbToLinear(0.0f) == doctest::Approx(0.0f));
    CHECK(SrgbToLinear(1.0f) == doctest::Approx(1.0f));
    CHECK(SrgbToLinear(0.04045f) == doctest::Approx(0.04045f / 12.92f).epsilon(1e-5f));
    CHECK(SrgbToLinear(0.5f) == doctest::Approx(0.21404114f).epsilon(1e-5f));
    CHECK(SrgbToLinear(-0.5f) == 0.0f);
    CHECK(SrgbToLinear(2.0f) == 1.0f);
    CHECK(SrgbToLinear(nan) == 0.0f);
    CHECK(SrgbToLinear(inf) == 1.0f);

    CHECK(LinearToSrgb(0.0f) == doctest::Approx(0.0f));
    CHECK(LinearToSrgb(1.0f) == doctest::Approx(1.0f));
    CHECK(LinearToSrgb(0.0031308f) == doctest::Approx(0.0031308f * 12.92f).epsilon(1e-5f));
    CHECK(LinearToSrgb(0.21404114f) == doctest::Approx(0.5f).epsilon(1e-5f));
    CHECK(LinearToSrgb(nan) == 0.0f);
    CHECK(LinearToSrgb(-1.0f) == 0.0f);
    CHECK(LinearToSrgb(3.0f) == 1.0f);

    static_assert(LinearColor::FromColor32(Color32{0u, 0u, 0u, 255u}) == kBlack);
    static_assert(LinearColor::FromColor32(Color32{255u, 255u, 255u, 255u}) == kWhite);
    for (u32 i = 0u; i <= 255u; ++i) {
        const auto v = static_cast<u8>(i);
        const Color32 src{v, static_cast<u8>(255u - v), v, v};
        const LinearColor lin = LinearColor::FromColor32(src);
        CHECK(lin.r == doctest::Approx(SrgbToLinear(static_cast<f32>(v) / 255.0f)).epsilon(1e-6f));
        CHECK(lin.g == doctest::Approx(SrgbToLinear(static_cast<f32>(255u - v) / 255.0f)).epsilon(1e-6f));
        CHECK(lin.b == doctest::Approx(SrgbToLinear(static_cast<f32>(v) / 255.0f)).epsilon(1e-6f));
        CHECK(lin.a == doctest::Approx(static_cast<f32>(v) / 255.0f).epsilon(1e-6f));
        const Color32 round = lin.ToColor32();
        CHECK(round == src);
    }

    constexpr LinearColor kC{0.8f, 0.4f, 0.2f, 0.5f};
    static_assert(kC.Premultiply() == LinearColor{0.4f, 0.2f, 0.1f, 0.5f});
    static_assert(LinearColor::FromVec4(kC.ToVec4()) == kC);
    static_assert(kWhite == LinearColor{1.0f, 1.0f, 1.0f, 1.0f});
    static_assert(kBlack == LinearColor{0.0f, 0.0f, 0.0f, 1.0f});
    static_assert(kTransparent == LinearColor{0.0f, 0.0f, 0.0f, 0.0f});
    CHECK(kC.ToVec4() == Vec4{0.8f, 0.4f, 0.2f, 0.5f});
}

TEST_CASE("color: Oklab round-trip, clamping, and perceptual mixing") {
    const Oklab ok_white = ToOklab(kWhite);
    CHECK(ok_white.l == doctest::Approx(1.0f).epsilon(1e-4f));
    CHECK(ok_white.a == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(ok_white.b == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(ok_white.alpha == doctest::Approx(1.0f));

    const Oklab ok_black = ToOklab(kBlack);
    CHECK(ok_black.l == doctest::Approx(0.0f).epsilon(1e-5f));

    const LinearColor samples[]{
        LinearColor{1.0f, 0.0f, 0.0f, 1.0f},
        LinearColor{0.0f, 1.0f, 0.0f, 0.75f},
        LinearColor{0.0f, 0.0f, 1.0f, 0.5f},
        LinearColor{0.65f, 0.25f, 0.85f, 0.9f},
    };
    for (const LinearColor& s : samples) {
        const LinearColor r = FromOklab(ToOklab(s));
        CHECK(r.r == doctest::Approx(s.r).epsilon(1e-4f));
        CHECK(r.g == doctest::Approx(s.g).epsilon(1e-4f));
        CHECK(r.b == doctest::Approx(s.b).epsilon(1e-4f));
        CHECK(r.a == doctest::Approx(s.a).epsilon(1e-5f));
    }

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const LinearColor from_nan = FromOklab(Oklab{nan, 0.1f, -0.1f, nan});
    CHECK(from_nan == LinearColor{0.0f, 0.0f, 0.0f, 0.0f});

    // Out-of-gamut Oklab clamps cleanly into [0, 1].
    const LinearColor clamped = FromOklab(Oklab{0.8f, 0.9f, -0.9f, 1.5f});
    CHECK(clamped.r >= 0.0f);
    CHECK(clamped.r <= 1.0f);
    CHECK(clamped.g >= 0.0f);
    CHECK(clamped.g <= 1.0f);
    CHECK(clamped.b >= 0.0f);
    CHECK(clamped.b <= 1.0f);
    CHECK(clamped.a == 1.0f);

    const LinearColor red{1.0f, 0.0f, 0.0f, 1.0f};
    const LinearColor cyan{0.0f, 1.0f, 1.0f, 1.0f};
    const LinearColor mid_lin = MixLinear(red, cyan, 0.5f);
    const LinearColor mid_ok = MixOklab(red, cyan, 0.5f);
    CHECK(ToOklab(mid_ok).l == doctest::Approx(0.5f * (ToOklab(red).l + ToOklab(cyan).l)).epsilon(1e-3f));
    CHECK(std::fabs(mid_ok.r - mid_lin.r) + std::fabs(mid_ok.g - mid_lin.g) + std::fabs(mid_ok.b - mid_lin.b) > 0.05f);
}

TEST_CASE("bounds: Rect geometry operations") {
    constexpr Rect kEmpty{};
    static_assert(kEmpty.empty());
    static_assert(!kEmpty.contains(Vec2{0.0f, 0.0f}));

    constexpr Rect kA{10.0f, 20.0f, 30.0f, 40.0f};
    constexpr Rect kB{25.0f, 40.0f, 30.0f, 40.0f};
    constexpr Rect kC{100.0f, 100.0f, 10.0f, 10.0f};

    static_assert(!kA.empty());
    static_assert(kA.Right() == 40.0f);
    static_assert(kA.Bottom() == 60.0f);
    static_assert(kA.Center() == Vec2{25.0f, 40.0f});
    static_assert(kA.contains(Vec2{10.0f, 20.0f}));
    static_assert(kA.contains(Vec2{40.0f, 60.0f}));
    static_assert(!kA.contains(Vec2{9.9f, 20.0f}));

    static_assert(kA.Intersects(kB));
    static_assert(!kA.Intersects(kC));
    static_assert(kA.Intersection(kB) == Rect{25.0f, 40.0f, 15.0f, 20.0f});
    static_assert(kA.Intersection(kC).empty());
    static_assert(kA.UnionWith(kB) == Rect{10.0f, 20.0f, 45.0f, 60.0f});
    static_assert(kEmpty.UnionWith(kA) == kA);
    static_assert(kA.Inset(5.0f) == Rect{15.0f, 25.0f, 20.0f, 30.0f});
    static_assert(kA.Inset(100.0f) == Rect{25.0f, 40.0f, 0.0f, 0.0f});
}

TEST_CASE("bounds: Bounds and Sphere operations") {
    Bounds box;
    CHECK(!box.Valid());
    CHECK(!box.contains(Vec3{0.0f}));

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    box.Expand(Vec3{nan, nan, nan});
    CHECK(!box.Valid());

    box.Expand(Vec3{-1.0f, -2.0f, -3.0f});
    box.Expand(Vec3{3.0f, 2.0f, 1.0f});
    REQUIRE(box.Valid());
    CHECK(box.Center() == Vec3{1.0f, 0.0f, -1.0f});
    CHECK(box.Extents() == Vec3{2.0f, 2.0f, 2.0f});
    CHECK(box.contains(Vec3{1.0f, 0.0f, -1.0f}));
    CHECK(!box.contains(Vec3{3.1f, 0.0f, -1.0f}));

    Bounds other{Vec3{2.0f, 1.0f, 0.0f}, Vec3{5.0f, 4.0f, 3.0f}};
    CHECK(box.Intersects(other));
    box.Expand(other);
    CHECK(box.max == Vec3{5.0f, 4.0f, 3.0f});

    const Bounds far_box{Vec3{10.0f, 10.0f, 10.0f}, Vec3{12.0f, 12.0f, 12.0f}};
    CHECK(!box.Intersects(far_box));

    constexpr Sphere kS1{Vec3{0.0f, 0.0f, 0.0f}, 2.0f};
    constexpr Sphere kS2{Vec3{3.5f, 0.0f, 0.0f}, 2.0f};
    constexpr Sphere kS3{Vec3{10.0f, 0.0f, 0.0f}, 1.0f};
    static_assert(kS1.contains(Vec3{1.0f, 1.0f, 1.0f}));
    static_assert(!kS1.contains(Vec3{2.1f, 0.0f, 0.0f}));
    static_assert(kS1.Intersects(kS2));
    static_assert(!kS1.Intersects(kS3));

    CHECK(kS1.Intersects(Bounds{Vec3{2.0f, -1.0f, -1.0f}, Vec3{4.0f, 1.0f, 1.0f}}));
    CHECK(!kS1.Intersects(Bounds{Vec3{2.1f, -1.0f, -1.0f}, Vec3{4.0f, 1.0f, 1.0f}}));
    CHECK(!Sphere{Vec3{0.0f}, -1.0f}.contains(Vec3{0.0f}));
}

TEST_CASE("bounds: Ray, Plane, Frustum, and ray intersections") {
    constexpr Ray kRay{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}};
    static_assert(kRay.at(3.0f) == Vec3{0.0f, 0.0f, 2.0f});

    constexpr Plane kPlane{Vec3{0.0f, 1.0f, 0.0f}, -2.0f};
    static_assert(kPlane.SignedDistance(Vec3{0.0f, 5.0f, 0.0f}) == 3.0f);
    static_assert(kPlane.SignedDistance(Vec3{0.0f, 1.0f, 0.0f}) == -1.0f);

    // Axis-aligned unit cube frustum [-1, 1]^3 with inward normals.
    constexpr Frustum kFrustum{{
        Plane{Vec3{1.0f, 0.0f, 0.0f}, 1.0f},
        Plane{Vec3{-1.0f, 0.0f, 0.0f}, 1.0f},
        Plane{Vec3{0.0f, 1.0f, 0.0f}, 1.0f},
        Plane{Vec3{0.0f, -1.0f, 0.0f}, 1.0f},
        Plane{Vec3{0.0f, 0.0f, 1.0f}, 1.0f},
        Plane{Vec3{0.0f, 0.0f, -1.0f}, 1.0f},
    }};
    static_assert(kFrustum.contains(Vec3{0.0f, 0.0f, 0.0f}));
    static_assert(!kFrustum.contains(Vec3{1.5f, 0.0f, 0.0f}));
    static_assert(kFrustum.Intersects(Sphere{Vec3{1.5f, 0.0f, 0.0f}, 0.6f}));
    static_assert(!kFrustum.Intersects(Sphere{Vec3{1.5f, 0.0f, 0.0f}, 0.4f}));
    static_assert(kFrustum.Intersects(Bounds{Vec3{0.5f, 0.5f, 0.5f}, Vec3{3.0f, 3.0f, 3.0f}}));
    static_assert(!kFrustum.Intersects(Bounds{Vec3{1.1f, 0.0f, 0.0f}, Vec3{2.0f, 1.0f, 1.0f}}));

    const Bounds unit_box{Vec3{-1.0f}, Vec3{1.0f}};
    const auto hit_box = IntersectRayAabb(kRay, unit_box);
    REQUIRE(hit_box.has_value());
    CHECK(*hit_box == doctest::Approx(4.0f));
    CHECK(IntersectRayAabb(Ray{Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, unit_box).value_or(-1.0f) == doctest::Approx(0.0f));
    CHECK(!IntersectRayAabb(Ray{Vec3{0.0f, 2.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, unit_box).has_value());
    CHECK(!IntersectRayAabb(Ray{Vec3{0.0f}, Vec3{0.0f}}, unit_box).has_value());

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    CHECK(!IntersectRayAabb(Ray{Vec3{0.0f}, Vec3{nan, 0.0f, 0.0f}}, unit_box).has_value());

    const Sphere unit_sphere{Vec3{0.0f}, 1.0f};
    const auto hit_sphere = IntersectRaySphere(kRay, unit_sphere);
    REQUIRE(hit_sphere.has_value());
    CHECK(*hit_sphere == doctest::Approx(4.0f));
    const auto from_inside = IntersectRaySphere(Ray{Vec3{0.0f}, Vec3{0.0f, 0.0f, -1.0f}}, unit_sphere);
    REQUIRE(from_inside.has_value());
    CHECK(*from_inside == doctest::Approx(1.0f));
    CHECK(!IntersectRaySphere(Ray{Vec3{0.0f, 2.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, unit_sphere).has_value());
    CHECK(!IntersectRaySphere(Ray{Vec3{0.0f}, Vec3{0.0f}}, unit_sphere).has_value());
    CHECK(!IntersectRaySphere(Ray{Vec3{0.0f}, Vec3{nan, 0.0f, 0.0f}}, unit_sphere).has_value());
}

} // namespace
