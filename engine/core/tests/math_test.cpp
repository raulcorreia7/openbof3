#include <engine/core/bounds.hpp>
#include <engine/core/color.hpp>
#include <engine/core/math.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <utility>

namespace {

using namespace core;

TEST_CASE("math: non-trivial transforms, angle wrap, and projections") {
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    CHECK(math::SafeRsqrt(0.0f, 7.0f) == doctest::Approx(7.0f));
    CHECK(math::SafeRsqrt(nan, 3.0f) == doctest::Approx(3.0f));
    CHECK(math::InverseLerp(5.0f, 5.0f, 5.0f) == doctest::Approx(0.0f));
    CHECK(math::WrapAngle(3.0f * math::kPi) == doctest::Approx(math::kPi).epsilon(1e-5f));
    CHECK(math::WrapAngle(math::LerpAngleShortest(math::DegToRad(350.0f), math::DegToRad(10.0f), 0.5f)) ==
          doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(math::SafeNormalize(Vec3{0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 1.0f, 0.0f});

    const auto sc = math::Sincos(math::kHalfPi);
    CHECK((math::Sin(0.0f) == doctest::Approx(0.0f) && math::Cos(0.0f) == doctest::Approx(1.0f) &&
           math::Tan(0.0f) == doctest::Approx(0.0f) && math::Atan2(1.0f, 1.0f) == doctest::Approx(math::kPi * 0.25f) &&
           sc.s == doctest::Approx(1.0f) && math::Sqrt(4.0f) == doctest::Approx(2.0f) &&
           math::Rsqrt(4.0f) == doctest::Approx(0.5f) && math::RadToDeg(math::kPi) == doctest::Approx(180.0f) &&
           math::Remap(5.0f, 0.0f, 10.0f, 0.0f, 100.0f) == doctest::Approx(50.0f) &&
           math::Smoothstep(0.0f, 1.0f, 0.5f) == doctest::Approx(0.5f) &&
           math::Fma(2.0f, 3.0f, 4.0f) == doctest::Approx(10.0f)));
    const Vec3 va{-1.5f, 2.2f, -3.7f};
    CHECK((math::Abs(va).x == doctest::Approx(1.5f) && math::Floor(va).y == doctest::Approx(2.0f) &&
           math::Ceil(va).y == doctest::Approx(3.0f) &&
           math::Fma(Vec3{2.0f}, Vec3{3.0f}, Vec3{1.0f}).x == doctest::Approx(7.0f) &&
           math::Reflect(Vec3{1.0f, -1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}).y == doctest::Approx(1.0f) &&
           math::Project(Vec3{3.0f, 4.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}).x == doctest::Approx(3.0f)));

    const Quat q90y = math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::kHalfPi);
    const Vec3 rot_x = math::Rotate(q90y, Vec3{1.0f, 0.0f, 0.0f});
    CHECK((rot_x.x == doctest::Approx(0.0f).epsilon(1e-5f) && rot_x.z == doctest::Approx(-1.0f).epsilon(1e-5f)));
    const Vec3 euler_in{0.25f, -0.5f, 0.1f};
    const Vec3 euler_out = math::QuatToEuler(math::QuatFromEuler(euler_in));
    CHECK((euler_out.x == doctest::Approx(euler_in.x).epsilon(1e-4f) &&
           euler_out.y == doctest::Approx(euler_in.y).epsilon(1e-4f) &&
           euler_out.z == doctest::Approx(euler_in.z).epsilon(1e-4f)));
    CHECK(std::abs(math::Dot(math::Slerp(q90y, -q90y, 0.5f), q90y)) > 0.9999f);
    CHECK(math::Rotate(math::ShortestArc(Vec3{1.0f, 0.0f, 0.0f}, Vec3{-1.0f, 0.0f, 0.0f}), Vec3{1.0f, 0.0f, 0.0f}).x ==
          doctest::Approx(-1.0f).epsilon(1e-5f));

    const Vec3 pos{3.0f, -2.0f, 5.0f};
    const Vec3 scl{2.0f, 3.0f, 4.0f};
    const Quat rot = math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::DegToRad(37.0f));
    const Mat4 direct = math::ComposeTrs(pos, rot, scl);
    const Mat4 ref = math::Translate(pos) * math::ToMat4(rot) * math::Scale(scl);
    const Mat4 rigid = math::ComposeTrs(pos, rot, Vec3{1.0f});
    const Mat4 prod_rigid = rigid * math::InverseRigid(rigid);
    const Mat4 prod_gen = direct * math::Inverse(direct);
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            const f32 eye = c == r ? 1.0f : 0.0f;
            CHECK(direct[c][r] == doctest::Approx(ref[c][r]).epsilon(1e-5f));
            CHECK(prod_rigid[c][r] == doctest::Approx(eye).epsilon(1e-5f));
            CHECK(prod_gen[c][r] == doctest::Approx(eye).epsilon(1e-4f));
        }
    }
    const Mat4 persp = math::PerspectiveZo(math::DegToRad(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    const Vec4 near_c = persp * Vec4{0.0f, 0.0f, -0.1f, 1.0f};
    const Vec4 far_c = persp * Vec4{0.0f, 0.0f, -100.0f, 1.0f};
    CHECK(near_c.z / near_c.w == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(far_c.z / far_c.w == doctest::Approx(1.0f).epsilon(1e-5f));
    const Mat4 ortho = math::OrthoZo(-10.0f, 10.0f, -5.0f, 5.0f, 1.0f, 11.0f);
    CHECK(math::TransformPoint(ortho, Vec3{0.0f, 0.0f, -1.0f}).z == doctest::Approx(0.0f));
    CHECK(math::TransformPoint(ortho, Vec3{0.0f, 0.0f, -11.0f}).z == doctest::Approx(1.0f));
    const Mat3 m3{1.0f};
    CHECK((math::Det(m3) == doctest::Approx(1.0f) && math::Det(rigid) == doctest::Approx(1.0f) &&
           math::Transpose(m3)[0][0] == doctest::Approx(1.0f) &&
           math::Transpose(rigid)[0][0] == doctest::Approx(rigid[0][0]) &&
           math::Length(math::TransformDir(rigid, Vec3{1.0f, 0.0f, 0.0f})) == doctest::Approx(1.0f)));
}

TEST_CASE("color: sRGB/Linear transfers and Oklab round-trip") {
    constexpr Color32 kC{0x12u, 0x34u, 0x56u, 0x78u};
    static_assert(kC.PackRgba8() == 0x78563412u && Color32::UnpackRgba8(0x78563412u) == kC);
    static_assert(LinearColor{0.8f, 0.4f, 0.2f, 0.5f}.Premultiply() == LinearColor{0.4f, 0.2f, 0.1f, 0.5f});

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    CHECK((SrgbToLinear(0.5f) == doctest::Approx(0.21404114f).epsilon(1e-5f) && SrgbToLinear(nan) == 0.0f &&
           LinearToSrgb(0.21404114f) == doctest::Approx(0.5f).epsilon(1e-5f) && LinearToSrgb(nan) == 0.0f));
    for (u32 i = 0u; i <= 255u; i += 17u) {
        const auto v = static_cast<u8>(i);
        const Color32 src{v, static_cast<u8>(255u - v), v, v};
        CHECK(LinearColor::FromColor32(src).ToColor32() == src);
    }

    for (const LinearColor s : {LinearColor{1.0f, 0.0f, 0.0f, 1.0f}, LinearColor{0.65f, 0.25f, 0.85f, 0.9f}}) {
        const LinearColor r = FromOklab(ToOklab(s));
        CHECK((r.r == doctest::Approx(s.r).epsilon(1e-4f) && r.g == doctest::Approx(s.g).epsilon(1e-4f) &&
               r.b == doctest::Approx(s.b).epsilon(1e-4f) && r.a == doctest::Approx(s.a).epsilon(1e-5f)));
    }
    CHECK(FromOklab(Oklab{nan, 0.1f, -0.1f, nan}) == LinearColor{0.0f, 0.0f, 0.0f, 0.0f});
    const LinearColor red{1.0f, 0.0f, 0.0f, 1.0f};
    const LinearColor cyan{0.0f, 1.0f, 1.0f, 1.0f};
    const LinearColor mid_ok = MixOklab(red, cyan, 0.5f);
    CHECK((ToOklab(mid_ok).l == doctest::Approx(0.5f * (ToOklab(red).l + ToOklab(cyan).l)).epsilon(1e-3f) &&
           Color::FromHexRgba(0xFF0000FFu).a > 0.0f && LinearColor::FromVec4(red.ToVec4()) == red &&
           MixLinear(red, cyan, 0.5f).r == doctest::Approx(0.5f)));
}

TEST_CASE("bounds: Bounds, Sphere, Frustum, and ray intersections") {
    constexpr Rect kA{10.0f, 20.0f, 30.0f, 40.0f};
    constexpr Rect kB{25.0f, 40.0f, 30.0f, 40.0f};
    static_assert(kA.Intersection(kB) == Rect{25.0f, 40.0f, 15.0f, 20.0f} &&
                  kA.Inset(100.0f) == Rect{25.0f, 40.0f, 0.0f, 0.0f} && kA.Center() == Vec2{25.0f, 40.0f} &&
                  kA.contains(Vec2{20.0f, 30.0f}) && kA.UnionWith(kB).w == 45.0f);
    const Segment2D s2{Vec2{0.0f, 0.0f}, Vec2{3.0f, 4.0f}};
    const Triangle2D t2{Vec2{0.0f, 0.0f}, Vec2{4.0f, 0.0f}, Vec2{0.0f, 3.0f}};
    const Quad2D q2{Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f}, Vec2{1.0f, 1.0f}, Vec2{0.0f, 1.0f}};
    CHECK((s2.LengthSq() == doctest::Approx(25.0f) && s2.Length() == doctest::Approx(5.0f) &&
           s2.ClosestPoint(Vec2{3.0f, 4.0f}).x == doctest::Approx(3.0f) && t2.Area() == doctest::Approx(6.0f) &&
           t2.Centroid().y == doctest::Approx(1.0f) && q2.ToTriangles().size() == 2u));

    const Segment3D s3{Vec3{0.0f, 0.0f, 0.0f}, Vec3{0.0f, 3.0f, 4.0f}};
    const Triangle3D t3{Vec3{0.0f, 0.0f, 0.0f}, Vec3{2.0f, 0.0f, 0.0f}, Vec3{0.0f, 2.0f, 0.0f}};
    CHECK((s3.LengthSq() == doctest::Approx(25.0f) && s3.Length() == doctest::Approx(5.0f) &&
           s3.ClosestPoint(Vec3{0.0f, 3.0f, 4.0f}).z == doctest::Approx(4.0f) && t3.Area() == doctest::Approx(2.0f) &&
           t3.Normal().z == doctest::Approx(1.0f)));

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    Bounds box;
    box.Expand(Vec3{nan, nan, nan});
    CHECK_FALSE(box.Valid());
    box.Expand(Vec3{-1.0f, -2.0f, -3.0f});
    box.Expand(Vec3{3.0f, 2.0f, 1.0f});
    CHECK((box.Valid() && box.Center() == Vec3{1.0f, 0.0f, -1.0f} && box.Extents() == Vec3{2.0f, 2.0f, 2.0f} &&
           box.contains(Vec3{0.0f}) && box.Intersects(Bounds{Vec3{2.0f, 1.0f, 0.0f}, Vec3{5.0f, 4.0f, 3.0f}})));

    constexpr Sphere kS1{Vec3{0.0f}, 2.0f};
    CHECK((kS1.contains(Vec3{1.0f, 0.0f, 0.0f}) &&
           kS1.Intersects(Bounds{Vec3{2.0f, -1.0f, -1.0f}, Vec3{4.0f, 1.0f, 1.0f}})));
    CHECK_FALSE(kS1.Intersects(Bounds{Vec3{2.1f, -1.0f, -1.0f}, Vec3{4.0f, 1.0f, 1.0f}}));

    constexpr Frustum kFrustum{{Plane{Vec3{1.0f, 0.0f, 0.0f}, 1.0f}, Plane{Vec3{-1.0f, 0.0f, 0.0f}, 1.0f},
                                Plane{Vec3{0.0f, 1.0f, 0.0f}, 1.0f}, Plane{Vec3{0.0f, -1.0f, 0.0f}, 1.0f},
                                Plane{Vec3{0.0f, 0.0f, 1.0f}, 1.0f}, Plane{Vec3{0.0f, 0.0f, -1.0f}, 1.0f}}};
    static_assert(kFrustum.contains(Vec3{0.0f}) && !kFrustum.contains(Vec3{1.5f, 0.0f, 0.0f}));
    static_assert(kFrustum.Intersects(Sphere{Vec3{1.5f, 0.0f, 0.0f}, 0.6f}) &&
                  !kFrustum.Intersects(Sphere{Vec3{1.5f, 0.0f, 0.0f}, 0.4f}));

    constexpr Ray kRay{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}};
    const Bounds ubox{Vec3{-1.0f}, Vec3{1.0f}};
    const Sphere usph{Vec3{0.0f}, 1.0f};
    CHECK(IntersectRayAabb(kRay, ubox).value_or(-1.0f) == doctest::Approx(4.0f));
    CHECK(IntersectRayBounds(kRay, ubox).value_or(-1.0f) == doctest::Approx(4.0f));
    CHECK(IntersectRaySphere(kRay, usph).value_or(-1.0f) == doctest::Approx(4.0f));
    for (const Ray miss :
         {Ray{Vec3{0.0f, 2.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, Ray{Vec3{0.0f}, Vec3{nan, 0.0f, 0.0f}}}) {
        CHECK_FALSE(IntersectRayAabb(miss, ubox).has_value());
        CHECK_FALSE(IntersectRaySphere(miss, usph).has_value());
    }
}

} // namespace
