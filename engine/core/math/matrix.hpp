#pragma once

// Zero-prefix Mat3/Mat4 aliases over GLM and thin math:: helpers (0-matmul TRS, rigid inverse, ZO projections).

#include <engine/core/math/quaternion.hpp>
#include <engine/core/math/scalar.hpp>
#include <engine/core/math/vector.hpp>

#ifndef GLM_FORCE_RADIANS
  #define GLM_FORCE_RADIANS
#endif
#ifndef GLM_FORCE_DEPTH_ZERO_TO_ONE
  #define GLM_FORCE_DEPTH_ZERO_TO_ONE
#endif

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <type_traits>

using Mat3 = glm::mat3;
using Mat4 = glm::mat4;

inline constexpr usize kMat3ExpectedBytes = 36u;
inline constexpr usize kMat4ExpectedBytes = 64u;
static_assert(sizeof(Mat3) == kMat3ExpectedBytes && std::is_trivially_copyable_v<Mat3>);
static_assert(sizeof(Mat4) == kMat4ExpectedBytes && std::is_trivially_copyable_v<Mat4>);

namespace core::math {

[[nodiscard]] constexpr Vec3 Mul(const Mat3& m, const Vec3& v) noexcept {
    return m * v;
}

[[nodiscard]] constexpr Mat3 Mul(const Mat3& a, const Mat3& b) noexcept {
    return a * b;
}

[[nodiscard]] constexpr Vec4 Mul(const Mat4& m, const Vec4& v) noexcept {
    return m * v;
}

[[nodiscard]] constexpr Mat4 Mul(const Mat4& a, const Mat4& b) noexcept {
    return a * b;
}

[[nodiscard]] constexpr Mat3 Transpose(const Mat3& m) noexcept {
    return glm::transpose(m);
}

[[nodiscard]] constexpr Mat4 Transpose(const Mat4& m) noexcept {
    return glm::transpose(m);
}

[[nodiscard]] constexpr f32 Det(const Mat3& m) noexcept {
    return glm::determinant(m);
}

[[nodiscard]] constexpr f32 Det(const Mat4& m) noexcept {
    return glm::determinant(m);
}

[[nodiscard]] constexpr Mat3 Inverse(const Mat3& m) noexcept {
    return glm::inverse(m);
}

[[nodiscard]] constexpr Mat4 Inverse(const Mat4& m) noexcept {
    return glm::inverse(m);
}

// Fast inverse for orthonormal rotation + translation matrices (no scale/shear).
[[nodiscard]] constexpr Mat4 InverseRigid(const Mat4& m) noexcept {
    const Vec4 c0{m[0].x, m[1].x, m[2].x, 0.0f};
    const Vec4 c1{m[0].y, m[1].y, m[2].y, 0.0f};
    const Vec4 c2{m[0].z, m[1].z, m[2].z, 0.0f};
    const Vec3 t{m[3].x, m[3].y, m[3].z};
    const Vec4 c3{
        -(c0.x * t.x + c1.x * t.y + c2.x * t.z),
        -(c0.y * t.x + c1.y * t.y + c2.y * t.z),
        -(c0.z * t.x + c1.z * t.y + c2.z * t.z),
        1.0f,
    };
    return Mat4{c0, c1, c2, c3};
}

// Direct 0-matmul TRS composition (T * R * S).
[[nodiscard]] inline Mat4 ComposeTrs(const Vec3& pos, const Quat& rot, const Vec3& scale_vec) noexcept {
    const Quat q = Normalize(rot);
    const f32 xx = q.x * q.x;
    const f32 yy = q.y * q.y;
    const f32 zz = q.z * q.z;
    const f32 xy = q.x * q.y;
    const f32 xz = q.x * q.z;
    const f32 yz = q.y * q.z;
    const f32 wx = q.w * q.x;
    const f32 wy = q.w * q.y;
    const f32 wz = q.w * q.z;
    return Mat4{
        Vec4{
            (1.0f - 2.0f * (yy + zz)) * scale_vec.x,
            2.0f * (xy + wz) * scale_vec.x,
            2.0f * (xz - wy) * scale_vec.x,
            0.0f,
        },
        Vec4{
            2.0f * (xy - wz) * scale_vec.y,
            (1.0f - 2.0f * (xx + zz)) * scale_vec.y,
            2.0f * (yz + wx) * scale_vec.y,
            0.0f,
        },
        Vec4{
            2.0f * (xz + wy) * scale_vec.z,
            2.0f * (yz - wx) * scale_vec.z,
            (1.0f - 2.0f * (xx + yy)) * scale_vec.z,
            0.0f,
        },
        Vec4{pos.x, pos.y, pos.z, 1.0f},
    };
}

[[nodiscard]] constexpr Mat4 Translate(const Vec3& pos) noexcept {
    return glm::translate(Mat4{1.0f}, pos);
}

[[nodiscard]] constexpr Mat4 Scale(const Vec3& s) noexcept {
    return glm::scale(Mat4{1.0f}, s);
}

[[nodiscard]] inline Mat3 ToMat3(const Quat& rot) noexcept {
    return glm::mat3_cast(Normalize(rot));
}

[[nodiscard]] inline Mat4 ToMat4(const Quat& rot) noexcept {
    return glm::mat4_cast(Normalize(rot));
}

[[nodiscard]] constexpr Mat3 ToMat3(const Mat4& m) noexcept {
    return Mat3{m};
}

[[nodiscard]] constexpr Mat4 ToMat4(const Mat3& m) noexcept {
    return Mat4{m};
}

[[nodiscard]] inline Mat4 LookAt(const Vec3& eye, const Vec3& center, const Vec3& up) noexcept {
    return glm::lookAtRH(eye, center, up);
}

[[nodiscard]] inline Mat4 PerspectiveZo(f32 fov_y_rad, f32 aspect, f32 z_near, f32 z_far) noexcept {
    const f32 safe_aspect = aspect > 0.0f ? aspect : 1.0f;
    return glm::perspectiveRH_ZO(fov_y_rad, safe_aspect, z_near, z_far);
}

[[nodiscard]] constexpr Mat4 OrthoZo(f32 left, f32 right, f32 bottom, f32 top, f32 z_near, f32 z_far) noexcept {
    return glm::orthoRH_ZO(left, right, bottom, top, z_near, z_far);
}

[[nodiscard]] constexpr Vec3 TransformPoint(const Mat4& m, const Vec3& p) noexcept {
    const Vec4 r = m * Vec4{p, 1.0f};
    return Vec3{r.x, r.y, r.z};
}

[[nodiscard]] constexpr Vec3 TransformDir(const Mat4& m, const Vec3& d) noexcept {
    const Vec4 r = m * Vec4{d, 0.0f};
    return Vec3{r.x, r.y, r.z};
}

} // namespace core::math

namespace core {

using ::Mat3;
using ::Mat4;

} // namespace core
