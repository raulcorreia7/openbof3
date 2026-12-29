#include <engine/core/bounds.hpp>
#include <engine/core/color.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <type_traits>
#include <utility>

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

TEST_CASE("math: global aliases, scalar helpers, vectors, quats, and matrices") {
    static_assert(std::is_same_v<u32, core::u32> && std::is_same_v<i64, core::i64> && std::is_same_v<f32, core::f32>);
    static_assert(std::is_same_v<usize, core::usize> && std::is_same_v<isize, core::isize>);
    static_assert(std::is_same_v<uptr, core::uptr>);
    static_assert(std::is_same_v<byte, core::byte> && std::is_same_v<Span<u8>, core::Span<u8>> &&
                  std::is_same_v<MutSpan<u8>, core::MutSpan<u8>>);
    static_assert(std::is_same_v<ByteSpan, core::ByteSpan> && std::is_same_v<Opt<i32>, core::Opt<i32>>);
    static_assert(std::is_same_v<Expected<i32, Str>, core::Expected<i32, Str>> &&
                  std::is_same_v<Handle<struct TestTag>, core::Handle<struct TestTag>>);
    static_assert(std::is_same_v<Str, core::Str> && std::is_same_v<StrView, core::StrView> &&
                  std::is_same_v<ZStrView, core::ZStrView>);
    static_assert(std::is_same_v<Color, Color32>);
    static_assert(sizeof(Vec2) == 8 && sizeof(Vec3) == 12 && sizeof(Vec4) == 16);
    static_assert(sizeof(DVec2) == 16 && sizeof(DVec3) == 24 && sizeof(DVec4) == 32);
    static_assert(sizeof(IVec2) == 8 && sizeof(IVec3) == 12 && sizeof(IVec4) == 16);
    static_assert(sizeof(UVec2) == 8 && sizeof(UVec3) == 12 && sizeof(UVec4) == 16);
    static_assert(sizeof(I16Vec2) == 4 && sizeof(I16Vec3) == 6 && sizeof(I64Vec2) == 16);
    static_assert(sizeof(Quat) == 16 && sizeof(Mat3) == 36 && sizeof(Mat4) == 64);

    // Scalar helpers and angle wrapping.
    const auto sc = math::Sincos(math::kHalfPi);
    CHECK(math::Sin(0.0f) == doctest::Approx(0.0f));
    CHECK(math::Cos(0.0f) == doctest::Approx(1.0f));
    CHECK(sc.s == doctest::Approx(1.0f));
    CHECK(sc.c == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(math::Tan(0.0f) == doctest::Approx(0.0f));
    CHECK(math::Atan2(1.0f, 0.0f) == doctest::Approx(math::kHalfPi));
    CHECK(math::Sqrt(9.0f) == doctest::Approx(3.0f));
    CHECK(math::Rsqrt(4.0f) == doctest::Approx(0.5f));
    CHECK(math::SafeRsqrt(0.0f, 7.0f) == doctest::Approx(7.0f));
    CHECK(math::SafeRsqrt(-1.0f, 9.0f) == doctest::Approx(9.0f));
    CHECK(math::SafeRsqrt(std::numeric_limits<f32>::quiet_NaN(), 3.0f) == doctest::Approx(3.0f));
    CHECK(math::Clamp(5.0f, 0.0f, 2.0f) == doctest::Approx(2.0f));
    CHECK(math::Saturate(-0.5f) == doctest::Approx(0.0f));
    CHECK(math::Saturate(1.5f) == doctest::Approx(1.0f));
    CHECK(math::Lerp(2.0f, 10.0f, 0.25f) == doctest::Approx(4.0f));
    CHECK(math::InverseLerp(2.0f, 10.0f, 4.0f) == doctest::Approx(0.25f));
    CHECK(math::InverseLerp(5.0f, 5.0f, 5.0f) == doctest::Approx(0.0f));
    CHECK(math::Remap(4.0f, 2.0f, 10.0f, 0.0f, 100.0f) == doctest::Approx(25.0f));
    CHECK(math::Smoothstep(0.0f, 1.0f, 0.5f) == doctest::Approx(0.5f));
    CHECK(math::Smoothstep(0.0f, 1.0f, -1.0f) == doctest::Approx(0.0f));
    CHECK(math::Smoothstep(0.0f, 1.0f, 2.0f) == doctest::Approx(1.0f));
    CHECK(math::DegToRad(180.0f) == doctest::Approx(math::kPi));
    CHECK(math::RadToDeg(math::kHalfPi) == doctest::Approx(90.0f));
    CHECK(math::WrapAngle(3.0f * math::kPi) == doctest::Approx(math::kPi).epsilon(1e-5f));
    CHECK(math::WrapAngle(math::LerpAngleShortest(math::DegToRad(350.0f), math::DegToRad(10.0f), 0.5f)) ==
          doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(math::Fma(2.0f, 3.0f, 4.0f) == doctest::Approx(10.0f));

    // Vectors.
    CHECK(math::Dot(Vec3{1.0f, 2.0f, 3.0f}, Vec3{4.0f, 5.0f, 6.0f}) == doctest::Approx(32.0f));
    CHECK(math::Dot(DVec3{1.0, 2.0, 3.0}, DVec3{4.0, 5.0, 6.0}) == doctest::Approx(32.0));
    CHECK(math::Cross(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 0.0f, 1.0f});
    CHECK(math::Length(Vec3{3.0f, 4.0f, 0.0f}) == doctest::Approx(5.0f));
    CHECK(math::Distance(Vec2{1.0f, 1.0f}, Vec2{4.0f, 5.0f}) == doctest::Approx(5.0f));
    CHECK(math::Length(math::Normalize(Vec3{3.0f, 4.0f, 0.0f})) == doctest::Approx(1.0f));
    CHECK(math::SafeNormalize(Vec3{0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 1.0f, 0.0f});
    CHECK(math::Lerp(Vec2{0.0f, 2.0f}, Vec2{10.0f, 6.0f}, 0.5f) == Vec2{5.0f, 4.0f});
    CHECK(math::Min(IVec3{3, -1, 5}, IVec3{1, 2, 4}) == IVec3{1, -1, 4});
    CHECK(math::Max(IVec3{3, -1, 5}, IVec3{1, 2, 4}) == IVec3{3, 2, 5});
    CHECK(math::Clamp(Vec2{-2.0f, 5.0f}, Vec2{0.0f, 0.0f}, Vec2{1.0f, 2.0f}) == Vec2{0.0f, 2.0f});
    CHECK(math::Abs(IVec2{-4, 7}) == IVec2{4, 7});
    CHECK(math::Round(Vec2{1.4f, 1.6f}) == Vec2{1.0f, 2.0f});
    CHECK(math::Floor(Vec2{1.9f, -1.1f}) == Vec2{1.0f, -2.0f});
    CHECK(math::Ceil(Vec2{1.1f, -1.9f}) == Vec2{2.0f, -1.0f});
    CHECK(math::Reflect(Vec2{1.0f, -1.0f}, Vec2{0.0f, 1.0f}) == Vec2{1.0f, 1.0f});
    CHECK(math::Project(Vec3{3.0f, 4.0f, 5.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 4.0f, 0.0f});
    CHECK(math::Fma(Vec2{2.0f, 3.0f}, Vec2{4.0f, 5.0f}, Vec2{1.0f, -1.0f}) == Vec2{9.0f, 14.0f});

    // Quaternions.
    const auto check_v3 = [](Vec3 a, Vec3 b, f32 eps = 1e-5f) {
        CHECK(a.x == doctest::Approx(b.x).epsilon(eps));
        CHECK(a.y == doctest::Approx(b.y).epsilon(eps));
        CHECK(a.z == doctest::Approx(b.z).epsilon(eps));
    };
    const Quat id{1.0f, 0.0f, 0.0f, 0.0f};
    CHECK(math::Rotate(id, Vec3{1.0f, 2.0f, 3.0f}) == Vec3{1.0f, 2.0f, 3.0f});
    const Quat q90y = math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::kHalfPi);
    check_v3(math::Rotate(q90y, Vec3{1.0f, 0.0f, 0.0f}), Vec3{0.0f, 0.0f, -1.0f});
    CHECK(std::abs(math::Dot(q90y * math::Inverse(q90y), id)) == doctest::Approx(1.0f).epsilon(1e-5f));
    const Vec3 euler_in{0.25f, -0.5f, 0.1f};
    check_v3(math::QuatToEuler(math::QuatFromEuler(euler_in)), euler_in, 1e-4f);
    CHECK(std::abs(math::Dot(math::Nlerp(q90y, -q90y, 0.5f), q90y)) > 0.9999f);
    CHECK(std::abs(math::Dot(math::Slerp(q90y, -q90y, 0.5f), q90y)) > 0.9999f);
    check_v3(math::Rotate(math::ShortestArc(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}), Vec3{1.0f, 0.0f, 0.0f}),
             Vec3{0.0f, 1.0f, 0.0f});
    CHECK(math::Rotate(math::ShortestArc(Vec3{1.0f, 0.0f, 0.0f}, Vec3{-1.0f, 0.0f, 0.0f}), Vec3{1.0f, 0.0f, 0.0f}).x ==
          doctest::Approx(-1.0f).epsilon(1e-5f));

    // Matrices & projections.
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
    const Mat3 m3{Vec3{2.0f, 0.0f, 0.0f}, Vec3{0.0f, 4.0f, 0.0f}, Vec3{0.0f, 0.0f, 5.0f}};
    CHECK(math::Det(m3) == doctest::Approx(40.0f));
    CHECK(math::Transpose(m3) == m3);
    CHECK((m3 * math::Inverse(m3))[1].y == doctest::Approx(1.0f));
    CHECK(math::TransformPoint(rigid, Vec3{0.0f}) == pos);
    CHECK(math::Length(math::TransformDir(rigid, Vec3{1.0f, 0.0f, 0.0f})) == doctest::Approx(1.0f));
    CHECK(
        math::TransformPoint(math::LookAt(Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f}, Vec3{0.0f, 1.0f, 0.0f}), Vec3{0.0f}).z ==
        doctest::Approx(-5.0f));
    const Mat4 persp = math::PerspectiveZo(math::DegToRad(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    const Vec4 near_c = persp * Vec4{0.0f, 0.0f, -0.1f, 1.0f};
    const Vec4 far_c = persp * Vec4{0.0f, 0.0f, -100.0f, 1.0f};
    CHECK(near_c.z / near_c.w == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(far_c.z / far_c.w == doctest::Approx(1.0f).epsilon(1e-5f));
    const Mat4 ortho = math::OrthoZo(-10.0f, 10.0f, -5.0f, 5.0f, 1.0f, 11.0f);
    CHECK(math::TransformPoint(ortho, Vec3{0.0f, 0.0f, -1.0f}).z == doctest::Approx(0.0f));
    CHECK(math::TransformPoint(ortho, Vec3{0.0f, 0.0f, -11.0f}).z == doctest::Approx(1.0f));
}

TEST_CASE("color: Color32, sRGB/Linear transfers, and Oklab round-trip/mixing") {
    constexpr Color32 kC{0x12u, 0x34u, 0x56u, 0x78u};
    static_assert(kC.PackRgba8() == 0x78563412u && Color32::UnpackRgba8(0x78563412u) == kC);
    static_assert(Color32::FromHexRgb(0xFF8040u) == Color32{0xFFu, 0x80u, 0x40u, 0xFFu});
    static_assert(Color32::FromHexRgb(0x112233u, 0x99u) == Color32{0x11u, 0x22u, 0x33u, 0x99u});
    static_assert(Color32::FromHexRgba(0x11223344u) == Color32{0x11u, 0x22u, 0x33u, 0x44u});
    static_assert(LinearColor::FromColor32(Color32{0u, 0u, 0u, 255u}) == kBlack);
    static_assert(LinearColor::FromColor32(Color32{255u, 255u, 255u, 255u}) == kWhite);
    constexpr LinearColor kLc{0.8f, 0.4f, 0.2f, 0.5f};
    static_assert(kLc.Premultiply() == LinearColor{0.4f, 0.2f, 0.1f, 0.5f});
    static_assert(LinearColor::FromVec4(kLc.ToVec4()) == kLc);
    static_assert(kWhite == LinearColor{1.0f, 1.0f, 1.0f, 1.0f} && kBlack == LinearColor{0.0f, 0.0f, 0.0f, 1.0f} &&
                  kTransparent == LinearColor{0.0f, 0.0f, 0.0f, 0.0f});

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const f32 inf = std::numeric_limits<f32>::infinity();
    for (const auto& [in, exp] : std::array<std::pair<f32, f32>, 8>{{{0.0f, 0.0f},
                                                                     {1.0f, 1.0f},
                                                                     {0.04045f, 0.04045f / 12.92f},
                                                                     {0.5f, 0.21404114f},
                                                                     {-0.5f, 0.0f},
                                                                     {2.0f, 1.0f},
                                                                     {nan, 0.0f},
                                                                     {inf, 1.0f}}}) {
        CHECK(SrgbToLinear(in) == doctest::Approx(exp).epsilon(1e-5f));
    }
    for (const auto& [in, exp] : std::array<std::pair<f32, f32>, 7>{{{0.0f, 0.0f},
                                                                     {1.0f, 1.0f},
                                                                     {0.0031308f, 0.0031308f * 12.92f},
                                                                     {0.21404114f, 0.5f},
                                                                     {nan, 0.0f},
                                                                     {-1.0f, 0.0f},
                                                                     {3.0f, 1.0f}}}) {
        CHECK(LinearToSrgb(in) == doctest::Approx(exp).epsilon(1e-5f));
    }
    for (u32 i = 0u; i <= 255u; ++i) {
        const auto v = static_cast<u8>(i);
        const Color32 src{v, static_cast<u8>(255u - v), v, v};
        const LinearColor lin = LinearColor::FromColor32(src);
        CHECK(lin.r == doctest::Approx(SrgbToLinear(static_cast<f32>(v) / 255.0f)).epsilon(1e-6f));
        CHECK(lin.a == doctest::Approx(static_cast<f32>(v) / 255.0f).epsilon(1e-6f));
        CHECK(lin.ToColor32() == src);
    }

    const Oklab ok_w = ToOklab(kWhite);
    CHECK((ok_w.l == doctest::Approx(1.0f).epsilon(1e-4f) && ok_w.a == doctest::Approx(0.0f).epsilon(1e-4f) &&
           ok_w.b == doctest::Approx(0.0f).epsilon(1e-4f) && ok_w.alpha == doctest::Approx(1.0f)));
    CHECK(ToOklab(kBlack).l == doctest::Approx(0.0f).epsilon(1e-5f));
    for (const LinearColor s : {LinearColor{1.0f, 0.0f, 0.0f, 1.0f}, LinearColor{0.0f, 1.0f, 0.0f, 0.75f},
                                LinearColor{0.0f, 0.0f, 1.0f, 0.5f}, LinearColor{0.65f, 0.25f, 0.85f, 0.9f}}) {
        const LinearColor r = FromOklab(ToOklab(s));
        CHECK((r.r == doctest::Approx(s.r).epsilon(1e-4f) && r.g == doctest::Approx(s.g).epsilon(1e-4f) &&
               r.b == doctest::Approx(s.b).epsilon(1e-4f) && r.a == doctest::Approx(s.a).epsilon(1e-5f)));
    }
    CHECK(FromOklab(Oklab{nan, 0.1f, -0.1f, nan}) == LinearColor{0.0f, 0.0f, 0.0f, 0.0f});
    const LinearColor cl = FromOklab(Oklab{0.8f, 0.9f, -0.9f, 1.5f});
    CHECK(
        (cl.r >= 0.0f && cl.r <= 1.0f && cl.g >= 0.0f && cl.g <= 1.0f && cl.b >= 0.0f && cl.b <= 1.0f && cl.a == 1.0f));
    const LinearColor red{1.0f, 0.0f, 0.0f, 1.0f};
    const LinearColor cyan{0.0f, 1.0f, 1.0f, 1.0f};
    const LinearColor mid_lin = MixLinear(red, cyan, 0.5f);
    const LinearColor mid_ok = MixOklab(red, cyan, 0.5f);
    CHECK(ToOklab(mid_ok).l == doctest::Approx(0.5f * (ToOklab(red).l + ToOklab(cyan).l)).epsilon(1e-3f));
    CHECK(std::fabs(mid_ok.r - mid_lin.r) + std::fabs(mid_ok.g - mid_lin.g) + std::fabs(mid_ok.b - mid_lin.b) > 0.05f);
}

TEST_CASE("bounds: Rect, Bounds, Sphere, Ray, Plane, Frustum, and intersections") {
    constexpr Rect kEmpty{};
    constexpr Rect kA{10.0f, 20.0f, 30.0f, 40.0f};
    constexpr Rect kB{25.0f, 40.0f, 30.0f, 40.0f};
    constexpr Rect kC{100.0f, 100.0f, 10.0f, 10.0f};
    static_assert(kEmpty.empty() && !kEmpty.contains(Vec2{0.0f}) && !kA.empty());
    static_assert(kA.Right() == 40.0f && kA.Bottom() == 60.0f && kA.Center() == Vec2{25.0f, 40.0f});
    static_assert(kA.contains(Vec2{10.0f, 20.0f}) && kA.contains(Vec2{40.0f, 60.0f}) &&
                  !kA.contains(Vec2{9.9f, 20.0f}));
    static_assert(kA.Intersects(kB) && !kA.Intersects(kC) && kA.Intersection(kB) == Rect{25.0f, 40.0f, 15.0f, 20.0f});
    static_assert(kA.Intersection(kC).empty() && kA.UnionWith(kB) == Rect{10.0f, 20.0f, 45.0f, 60.0f} &&
                  kEmpty.UnionWith(kA) == kA);
    static_assert(kA.Inset(5.0f) == Rect{15.0f, 25.0f, 20.0f, 30.0f} &&
                  kA.Inset(100.0f) == Rect{25.0f, 40.0f, 0.0f, 0.0f});

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    Bounds box;
    CHECK((!box.Valid() && !box.contains(Vec3{0.0f})));
    box.Expand(Vec3{nan, nan, nan});
    CHECK_FALSE(box.Valid());
    box.Expand(Vec3{-1.0f, -2.0f, -3.0f});
    box.Expand(Vec3{3.0f, 2.0f, 1.0f});
    REQUIRE(box.Valid());
    CHECK((box.Center() == Vec3{1.0f, 0.0f, -1.0f} && box.Extents() == Vec3{2.0f} &&
           box.contains(Vec3{1.0f, 0.0f, -1.0f}) && !box.contains(Vec3{3.1f, 0.0f, -1.0f})));
    const Bounds other{Vec3{2.0f, 1.0f, 0.0f}, Vec3{5.0f, 4.0f, 3.0f}};
    CHECK(box.Intersects(other));
    box.Expand(other);
    CHECK((box.max == Vec3{5.0f, 4.0f, 3.0f} && !box.Intersects(Bounds{Vec3{10.0f}, Vec3{12.0f}})));

    constexpr Sphere kS1{Vec3{0.0f}, 2.0f};
    constexpr Sphere kS2{Vec3{3.5f, 0.0f, 0.0f}, 2.0f};
    constexpr Sphere kS3{Vec3{10.0f, 0.0f, 0.0f}, 1.0f};
    static_assert(kS1.contains(Vec3{1.0f}) && !kS1.contains(Vec3{2.1f, 0.0f, 0.0f}) && kS1.Intersects(kS2) &&
                  !kS1.Intersects(kS3));
    CHECK(kS1.Intersects(Bounds{Vec3{2.0f, -1.0f, -1.0f}, Vec3{4.0f, 1.0f, 1.0f}}));
    CHECK_FALSE(kS1.Intersects(Bounds{Vec3{2.1f, -1.0f, -1.0f}, Vec3{4.0f, 1.0f, 1.0f}}));
    CHECK_FALSE(Sphere{Vec3{0.0f}, -1.0f}.contains(Vec3{0.0f}));

    constexpr Ray kRay{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}};
    constexpr Plane kPlane{Vec3{0.0f, 1.0f, 0.0f}, -2.0f};
    static_assert(kRay.at(3.0f) == Vec3{0.0f, 0.0f, 2.0f} && kPlane.SignedDistance(Vec3{0.0f, 5.0f, 0.0f}) == 3.0f &&
                  kPlane.SignedDistance(Vec3{0.0f, 1.0f, 0.0f}) == -1.0f);

    constexpr Frustum kFrustum{{
        Plane{Vec3{1.0f, 0.0f, 0.0f}, 1.0f},
        Plane{Vec3{-1.0f, 0.0f, 0.0f}, 1.0f},
        Plane{Vec3{0.0f, 1.0f, 0.0f}, 1.0f},
        Plane{Vec3{0.0f, -1.0f, 0.0f}, 1.0f},
        Plane{Vec3{0.0f, 0.0f, 1.0f}, 1.0f},
        Plane{Vec3{0.0f, 0.0f, -1.0f}, 1.0f},
    }};
    static_assert(kFrustum.contains(Vec3{0.0f}) && !kFrustum.contains(Vec3{1.5f, 0.0f, 0.0f}));
    static_assert(kFrustum.Intersects(Sphere{Vec3{1.5f, 0.0f, 0.0f}, 0.6f}) &&
                  !kFrustum.Intersects(Sphere{Vec3{1.5f, 0.0f, 0.0f}, 0.4f}));
    static_assert(kFrustum.Intersects(Bounds{Vec3{0.5f}, Vec3{3.0f}}) &&
                  !kFrustum.Intersects(Bounds{Vec3{1.1f, 0.0f, 0.0f}, Vec3{2.0f, 1.0f, 1.0f}}));

    const Bounds ubox{Vec3{-1.0f}, Vec3{1.0f}};
    const Sphere usph{Vec3{0.0f}, 1.0f};
    CHECK(IntersectRayAabb(kRay, ubox).value_or(-1.0f) == doctest::Approx(4.0f));
    CHECK(IntersectRayAabb(Ray{Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, ubox).value_or(-1.0f) == doctest::Approx(0.0f));
    CHECK(IntersectRaySphere(kRay, usph).value_or(-1.0f) == doctest::Approx(4.0f));
    CHECK(IntersectRaySphere(Ray{Vec3{0.0f}, Vec3{0.0f, 0.0f, -1.0f}}, usph).value_or(-1.0f) == doctest::Approx(1.0f));
    for (const Ray miss : {Ray{Vec3{0.0f, 2.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, Ray{Vec3{0.0f}, Vec3{0.0f}},
                           Ray{Vec3{0.0f}, Vec3{nan, 0.0f, 0.0f}}}) {
        CHECK_FALSE(IntersectRayAabb(miss, ubox).has_value());
        CHECK_FALSE(IntersectRaySphere(miss, usph).has_value());
    }
}

} // namespace
