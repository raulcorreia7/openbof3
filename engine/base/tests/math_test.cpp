#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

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
    static_assert(std::is_same_v<Bounds, AABB3D>);
    static_assert(std::is_same_v<Sphere, Sphere3D>);
    static_assert(std::is_same_v<Plane, Plane3D>);
    static_assert(std::is_same_v<Ray, Ray3D>);
    static_assert(std::is_same_v<Rect, Rect2D>);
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
    CHECK(math::sin(0.0f) == doctest::Approx(0.0f));
    CHECK(math::cos(0.0f) == doctest::Approx(1.0f));
    const auto sc = math::sincos(math::kHalfPi);
    CHECK(sc.s == doctest::Approx(1.0f));
    CHECK(sc.c == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(math::tan(0.0f) == doctest::Approx(0.0f));
    CHECK(math::atan2(1.0f, 0.0f) == doctest::Approx(math::kHalfPi));
    CHECK(math::sqrt(9.0f) == doctest::Approx(3.0f));
    CHECK(math::rsqrt(4.0f) == doctest::Approx(0.5f));
    CHECK(math::safe_rsqrt(0.0f, 7.0f) == doctest::Approx(7.0f));
    CHECK(math::safe_rsqrt(-1.0f, 9.0f) == doctest::Approx(9.0f));
    CHECK(math::safe_rsqrt(std::numeric_limits<f32>::quiet_NaN(), 3.0f) == doctest::Approx(3.0f));

    CHECK(math::clamp(5.0f, 0.0f, 2.0f) == doctest::Approx(2.0f));
    CHECK(math::saturate(-0.5f) == doctest::Approx(0.0f));
    CHECK(math::saturate(1.5f) == doctest::Approx(1.0f));
    CHECK(math::lerp(2.0f, 10.0f, 0.25f) == doctest::Approx(4.0f));
    CHECK(math::inverse_lerp(2.0f, 10.0f, 4.0f) == doctest::Approx(0.25f));
    CHECK(math::inverse_lerp(5.0f, 5.0f, 5.0f) == doctest::Approx(0.0f));
    CHECK(math::remap(4.0f, 2.0f, 10.0f, 0.0f, 100.0f) == doctest::Approx(25.0f));
    CHECK(math::smoothstep(0.0f, 1.0f, 0.5f) == doctest::Approx(0.5f));
    CHECK(math::smoothstep(0.0f, 1.0f, -1.0f) == doctest::Approx(0.0f));
    CHECK(math::smoothstep(0.0f, 1.0f, 2.0f) == doctest::Approx(1.0f));

    CHECK(math::deg_to_rad(180.0f) == doctest::Approx(math::kPi));
    CHECK(math::rad_to_deg(math::kHalfPi) == doctest::Approx(90.0f));
    CHECK(math::wrap_angle(3.0f * math::kPi) == doctest::Approx(math::kPi).epsilon(1e-5f));
    const f32 mid_angle = math::lerp_angle_shortest(math::deg_to_rad(350.0f), math::deg_to_rad(10.0f), 0.5f);
    CHECK(math::wrap_angle(mid_angle) == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(math::fma(2.0f, 3.0f, 4.0f) == doctest::Approx(10.0f));
}

TEST_CASE("math: vectors and GLM-backed helpers") {
    constexpr Vec3 a{1.0f, 2.0f, 3.0f};
    constexpr Vec3 b{4.0f, 5.0f, 6.0f};
    CHECK(a[0] == 1.0f);
    CHECK(a[1] == 2.0f);
    CHECK(a[2] == 3.0f);
    CHECK(a + b == Vec3{5.0f, 7.0f, 9.0f});
    CHECK(b - a == Vec3{3.0f, 3.0f, 3.0f});
    CHECK(a * 2.0f == Vec3{2.0f, 4.0f, 6.0f});
    CHECK(2.0f * a == Vec3{2.0f, 4.0f, 6.0f});
    CHECK(math::dot(a, b) == doctest::Approx(32.0f));
    CHECK(math::cross(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 0.0f, 1.0f});

    CHECK(math::length(Vec3{3.0f, 4.0f, 0.0f}) == doctest::Approx(5.0f));
    CHECK(math::distance(Vec2{1.0f, 1.0f}, Vec2{4.0f, 5.0f}) == doctest::Approx(5.0f));
    CHECK(math::length(math::normalize(Vec3{3.0f, 4.0f, 0.0f})) == doctest::Approx(1.0f));
    CHECK(math::safe_normalize(Vec3{0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 1.0f, 0.0f});
    CHECK(math::lerp(Vec2{0.0f, 2.0f}, Vec2{10.0f, 6.0f}, 0.5f) == Vec2{5.0f, 4.0f});
    CHECK(math::min(IVec3{3, -1, 5}, IVec3{1, 2, 4}) == IVec3{1, -1, 4});
    CHECK(math::max(IVec3{3, -1, 5}, IVec3{1, 2, 4}) == IVec3{3, 2, 5});
    CHECK(math::clamp(Vec2{-2.0f, 5.0f}, Vec2{0.0f, 0.0f}, Vec2{1.0f, 2.0f}) == Vec2{0.0f, 2.0f});
    CHECK(math::abs(IVec2{-4, 7}) == IVec2{4, 7});
    CHECK(math::round(Vec2{1.4f, 1.6f}) == Vec2{1.0f, 2.0f});
    CHECK(math::floor(Vec2{1.9f, -1.1f}) == Vec2{1.0f, -2.0f});
    CHECK(math::ceil(Vec2{1.1f, -1.9f}) == Vec2{2.0f, -1.0f});
    CHECK(math::reflect(Vec2{1.0f, -1.0f}, Vec2{0.0f, 1.0f}) == Vec2{1.0f, 1.0f});
    CHECK(math::project(Vec3{3.0f, 4.0f, 5.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 4.0f, 0.0f});
    CHECK(math::fma(Vec2{2.0f, 3.0f}, Vec2{4.0f, 5.0f}, Vec2{1.0f, -1.0f}) == Vec2{9.0f, 14.0f});

    const I16Vec2 s16_a{10, -20};
    const I16Vec2 s16_b{5, 7};
    CHECK(s16_a + s16_b == I16Vec2{15, -13});
    CHECK(math::dot(DVec3{1.0, 2.0, 3.0}, DVec3{4.0, 5.0, 6.0}) == doctest::Approx(32.0));

    // Vec4 retains GLM .r/.g/.b/.a swizzle compatibility.
    const Vec4 color_v{0.1f, 0.2f, 0.3f, 0.4f};
    CHECK(color_v.r == doctest::Approx(0.1f));
    CHECK(color_v.a == doctest::Approx(0.4f));
}

TEST_CASE("math: quaternion algebra, rotation, conversion, and interpolation") {
    const Quat id{1.0f, 0.0f, 0.0f, 0.0f};
    CHECK(math::rotate(id, Vec3{1.0f, 2.0f, 3.0f}) == Vec3{1.0f, 2.0f, 3.0f});

    const Quat q90y = math::quat_from_axis_angle(Vec3{0.0f, 1.0f, 0.0f}, math::kHalfPi);
    const Vec3 rot_x = math::rotate(q90y, Vec3{1.0f, 0.0f, 0.0f});
    CHECK(rot_x.x == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(rot_x.y == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(rot_x.z == doctest::Approx(-1.0f).epsilon(1e-5f));

    const Quat prod = q90y * math::inverse(q90y);
    CHECK(std::abs(math::dot(prod, id)) == doctest::Approx(1.0f).epsilon(1e-5f));

    const Vec3 euler_in{0.25f, -0.5f, 0.1f};
    const Quat from_e = math::quat_from_euler(euler_in);
    const Vec3 euler_out = math::quat_to_euler(from_e);
    CHECK(euler_out.x == doctest::Approx(euler_in.x).epsilon(1e-4f));
    CHECK(euler_out.y == doctest::Approx(euler_in.y).epsilon(1e-4f));
    CHECK(euler_out.z == doctest::Approx(euler_in.z).epsilon(1e-4f));

    // Shortest-arc slerp/nlerp across antipodal hemispheres.
    const Quat n_mid = math::nlerp(q90y, -q90y, 0.5f);
    const Quat s_mid = math::slerp(q90y, -q90y, 0.5f);
    CHECK(std::abs(math::dot(n_mid, q90y)) > 0.9999f);
    CHECK(std::abs(math::dot(s_mid, q90y)) > 0.9999f);

    const Quat q_arc = math::shortest_arc(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 arc_res = math::rotate(q_arc, Vec3{1.0f, 0.0f, 0.0f});
    CHECK(arc_res.x == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(arc_res.y == doctest::Approx(1.0f).epsilon(1e-5f));
    CHECK(arc_res.z == doctest::Approx(0.0f).epsilon(1e-5f));

    const Quat q_flip = math::shortest_arc(Vec3{1.0f, 0.0f, 0.0f}, Vec3{-1.0f, 0.0f, 0.0f});
    CHECK(math::rotate(q_flip, Vec3{1.0f, 0.0f, 0.0f}).x == doctest::Approx(-1.0f).epsilon(1e-5f));
}

TEST_CASE("math: Mat3/Mat4 inverse, inverse_rigid, compose_trs, and projections") {
    const Vec3 pos{3.0f, -2.0f, 5.0f};
    const Quat rot = math::quat_from_axis_angle(Vec3{0.0f, 1.0f, 0.0f}, math::deg_to_rad(37.0f));
    const Vec3 scl{2.0f, 3.0f, 4.0f};

    const Mat4 direct = math::compose_trs(pos, rot, scl);
    const Mat4 ref = math::translate(pos) * math::to_mat4(rot) * math::scale(scl);
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            CHECK(direct[c][r] == doctest::Approx(ref[c][r]).epsilon(1e-5f));
        }
    }

    const Mat4 rigid = math::compose_trs(pos, rot, Vec3{1.0f});
    const Mat4 rigid_inv = math::inverse_rigid(rigid);
    const Mat4 prod_rigid = rigid * rigid_inv;
    const Mat4 prod_gen = direct * math::inverse(direct);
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
    CHECK(math::det(m3) == doctest::Approx(40.0f));
    CHECK(math::transpose(m3) == m3);
    CHECK((m3 * math::inverse(m3))[1].y == doctest::Approx(1.0f));

    CHECK(math::transform_point(rigid, Vec3{0.0f}) == Vec3{3.0f, -2.0f, 5.0f});
    CHECK(math::length(math::transform_dir(rigid, Vec3{1.0f, 0.0f, 0.0f})) == doctest::Approx(1.0f));

    const Mat4 view = math::look_at(Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 origin_view = math::transform_point(view, Vec3{0.0f, 0.0f, 0.0f});
    CHECK(origin_view.z == doctest::Approx(-5.0f));

    const Mat4 persp = math::perspective_zo(math::deg_to_rad(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    const Vec4 near_clip = persp * Vec4{0.0f, 0.0f, -0.1f, 1.0f};
    const Vec4 far_clip = persp * Vec4{0.0f, 0.0f, -100.0f, 1.0f};
    CHECK(near_clip.z / near_clip.w == doctest::Approx(0.0f).epsilon(1e-5f));
    CHECK(far_clip.z / far_clip.w == doctest::Approx(1.0f).epsilon(1e-5f));

    const Mat4 ortho = math::ortho_zo(-10.0f, 10.0f, -5.0f, 5.0f, 1.0f, 11.0f);
    CHECK(math::transform_point(ortho, Vec3{0.0f, 0.0f, -1.0f}).z == doctest::Approx(0.0f));
    CHECK(math::transform_point(ortho, Vec3{0.0f, 0.0f, -11.0f}).z == doctest::Approx(1.0f));
}

} // namespace
