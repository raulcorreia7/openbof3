#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <type_traits>

namespace {

TEST_CASE("math: global zero-prefix foundational types and short aliases") {
    static_assert(std::is_same_v<u32, core::u32>);
    static_assert(std::is_same_v<i64, core::i64>);
    static_assert(std::is_same_v<f32, core::f32>);
    static_assert(std::is_same_v<usize, core::usize>);
    static_assert(std::is_same_v<isize, core::isize>);
    static_assert(std::is_same_v<uptr, core::uptr>);
    static_assert(std::is_same_v<byte, core::byte>);
    static_assert(std::is_same_v<Span<u8>, core::Span<u8>>);
    static_assert(std::is_same_v<MutSpan<u8>, core::MutSpan<u8>>);
    static_assert(std::is_same_v<ByteSpan, core::ByteSpan>);
    static_assert(std::is_same_v<Opt<i32>, core::Opt<i32>>);
    static_assert(std::is_same_v<Expected<i32, Str>, core::Expected<i32, Str>>);
    static_assert(std::is_same_v<Handle<struct TestTag>, core::Handle<struct TestTag>>);
    static_assert(std::is_same_v<Str, core::Str>);
    static_assert(std::is_same_v<StrView, core::StrView>);
    static_assert(std::is_same_v<ZStrView, core::ZStrView>);
    static_assert(std::is_same_v<Color, Color32>);
    static_assert(sizeof(Vec2) == 8 && sizeof(Vec3) == 12 && sizeof(Vec4) == 16);
    static_assert(sizeof(DVec2) == 16 && sizeof(DVec3) == 24 && sizeof(DVec4) == 32);
    static_assert(sizeof(IVec2) == 8 && sizeof(IVec3) == 12 && sizeof(IVec4) == 16);
    static_assert(sizeof(UVec2) == 8 && sizeof(UVec3) == 12 && sizeof(UVec4) == 16);
    static_assert(sizeof(I16Vec2) == 4 && sizeof(I16Vec3) == 6 && sizeof(I64Vec2) == 16);
    static_assert(sizeof(Quat) == 16 && sizeof(Mat3) == 36 && sizeof(Mat4) == 64);
    CHECK(sizeof(Mat4) == 64);
}

TEST_CASE("math: scalar helpers and angle wrapping") {
    CHECK(math::Sin(0.0f) == doctest::Approx(0.0f));
    CHECK(math::Cos(0.0f) == doctest::Approx(1.0f));
    const auto sc = math::Sincos(math::kHalfPi);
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
    const f32 mid_angle = math::LerpAngleShortest(math::DegToRad(350.0f), math::DegToRad(10.0f), 0.5f);
    CHECK(math::WrapAngle(mid_angle) == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(math::Fma(2.0f, 3.0f, 4.0f) == doctest::Approx(10.0f));
}

TEST_CASE("math: vectors and GLM-backed helpers") {
    constexpr Vec3 kA{1.0f, 2.0f, 3.0f};
    constexpr Vec3 kB{4.0f, 5.0f, 6.0f};
    CHECK(kA[0] == 1.0f);
    CHECK(kA[1] == 2.0f);
    CHECK(kA[2] == 3.0f);
    CHECK(kA + kB == Vec3{5.0f, 7.0f, 9.0f});
    CHECK(kB - kA == Vec3{3.0f, 3.0f, 3.0f});
    CHECK(kA * 2.0f == Vec3{2.0f, 4.0f, 6.0f});
    CHECK(2.0f * kA == Vec3{2.0f, 4.0f, 6.0f});
    CHECK(math::Dot(kA, kB) == doctest::Approx(32.0f));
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

    const I16Vec2 s16_a{10, -20};
    const I16Vec2 s16_b{5, 7};
    CHECK(s16_a + s16_b == I16Vec2{15, -13});
    CHECK(math::Dot(DVec3{1.0, 2.0, 3.0}, DVec3{4.0, 5.0, 6.0}) == doctest::Approx(32.0));

    // Vec4 retains GLM .r/.g/.b/.a swizzle compatibility.
    const Vec4 color_v{0.1f, 0.2f, 0.3f, 0.4f};
    CHECK(color_v.r == doctest::Approx(0.1f));
    CHECK(color_v.a == doctest::Approx(0.4f));
}

TEST_CASE("math: quaternion algebra, rotation, conversion, and interpolation") {
    const Quat id{1.0f, 0.0f, 0.0f, 0.0f};
    CHECK(math::Rotate(id, Vec3{1.0f, 2.0f, 3.0f}) == Vec3{1.0f, 2.0f, 3.0f});

    const Quat q90y = math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::kHalfPi);
    const Vec3 rot_x = math::Rotate(q90y, Vec3{1.0f, 0.0f, 0.0f});
    CHECK(rot_x.x == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(rot_x.y == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(rot_x.z == doctest::Approx(-1.0f).epsilon(1e-5f));

    const Quat prod = q90y * math::Inverse(q90y);
    CHECK(std::abs(math::Dot(prod, id)) == doctest::Approx(1.0f).epsilon(1e-5f));

    const Vec3 euler_in{0.25f, -0.5f, 0.1f};
    const Quat from_e = math::QuatFromEuler(euler_in);
    const Vec3 euler_out = math::QuatToEuler(from_e);
    CHECK(euler_out.x == doctest::Approx(euler_in.x).epsilon(1e-4f));
    CHECK(euler_out.y == doctest::Approx(euler_in.y).epsilon(1e-4f));
    CHECK(euler_out.z == doctest::Approx(euler_in.z).epsilon(1e-4f));

    // Shortest-arc slerp/nlerp across antipodal hemispheres.
    const Quat n_mid = math::Nlerp(q90y, -q90y, 0.5f);
    const Quat s_mid = math::Slerp(q90y, -q90y, 0.5f);
    CHECK(std::abs(math::Dot(n_mid, q90y)) > 0.9999f);
    CHECK(std::abs(math::Dot(s_mid, q90y)) > 0.9999f);

    const Quat q_arc = math::ShortestArc(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 arc_res = math::Rotate(q_arc, Vec3{1.0f, 0.0f, 0.0f});
    CHECK(arc_res.x == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(arc_res.y == doctest::Approx(1.0f).epsilon(1e-5f));
    CHECK(arc_res.z == doctest::Approx(0.0f).epsilon(1e-5f));

    const Quat q_flip = math::ShortestArc(Vec3{1.0f, 0.0f, 0.0f}, Vec3{-1.0f, 0.0f, 0.0f});
    CHECK(math::Rotate(q_flip, Vec3{1.0f, 0.0f, 0.0f}).x == doctest::Approx(-1.0f).epsilon(1e-5f));
}

TEST_CASE("math: Mat3/Mat4 inverse, inverse_rigid, compose_trs, and projections") {
    const Vec3 pos{3.0f, -2.0f, 5.0f};
    const Quat rot = math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::DegToRad(37.0f));
    const Vec3 scl{2.0f, 3.0f, 4.0f};

    const Mat4 direct = math::ComposeTrs(pos, rot, scl);
    const Mat4 ref = math::Translate(pos) * math::ToMat4(rot) * math::Scale(scl);
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            CHECK(direct[c][r] == doctest::Approx(ref[c][r]).epsilon(1e-5f));
        }
    }

    const Mat4 rigid = math::ComposeTrs(pos, rot, Vec3{1.0f});
    const Mat4 rigid_inv = math::InverseRigid(rigid);
    const Mat4 prod_rigid = rigid * rigid_inv;
    const Mat4 prod_gen = direct * math::Inverse(direct);
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            const f32 expected = c == r ? 1.0f : 0.0f;
            CHECK(prod_rigid[c][r] == doctest::Approx(expected).epsilon(1e-5f));
            CHECK(prod_gen[c][r] == doctest::Approx(expected).epsilon(1e-4f));
        }
    }

    const Mat3 m3{
        Vec3{2.0f, 0.0f, 0.0f},
        Vec3{0.0f, 4.0f, 0.0f},
        Vec3{0.0f, 0.0f, 5.0f},
    };
    CHECK(math::Det(m3) == doctest::Approx(40.0f));
    CHECK(math::Transpose(m3) == m3);
    CHECK((m3 * math::Inverse(m3))[1].y == doctest::Approx(1.0f));

    CHECK(math::TransformPoint(rigid, Vec3{0.0f}) == Vec3{3.0f, -2.0f, 5.0f});
    CHECK(math::Length(math::TransformDir(rigid, Vec3{1.0f, 0.0f, 0.0f})) == doctest::Approx(1.0f));

    const Mat4 view = math::LookAt(Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 origin_view = math::TransformPoint(view, Vec3{0.0f, 0.0f, 0.0f});
    CHECK(origin_view.z == doctest::Approx(-5.0f));

    const Mat4 persp = math::PerspectiveZo(math::DegToRad(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    const Vec4 near_clip = persp * Vec4{0.0f, 0.0f, -0.1f, 1.0f};
    const Vec4 far_clip = persp * Vec4{0.0f, 0.0f, -100.0f, 1.0f};
    CHECK(near_clip.z / near_clip.w == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(far_clip.z / far_clip.w == doctest::Approx(1.0f).epsilon(1e-5f));

    const Mat4 ortho = math::OrthoZo(-10.0f, 10.0f, -5.0f, 5.0f, 1.0f, 11.0f);
    CHECK(math::TransformPoint(ortho, Vec3{0.0f, 0.0f, -1.0f}).z == doctest::Approx(0.0f));
    CHECK(math::TransformPoint(ortho, Vec3{0.0f, 0.0f, -11.0f}).z == doctest::Approx(1.0f));
}

} // namespace
