#pragma once

// Zero-prefix quaternion alias over GLM and thin math:: helpers.

#include <engine/base/math/scalar.hpp>
#include <engine/base/math/vector.hpp>

#ifndef GLM_FORCE_RADIANS
  #define GLM_FORCE_RADIANS
#endif
#ifndef GLM_FORCE_DEPTH_ZERO_TO_ONE
  #define GLM_FORCE_DEPTH_ZERO_TO_ONE
#endif

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <type_traits>

using Quat = glm::quat;

static_assert(sizeof(Quat) == 16 && std::is_trivially_copyable_v<Quat>);

namespace math {

[[nodiscard]] constexpr f32 dot(const Quat& a, const Quat& b) noexcept {
    return glm::dot(a, b);
}

[[nodiscard]] constexpr f32 length_sq(const Quat& q) noexcept {
    return glm::dot(q, q);
}

[[nodiscard]] inline f32 length(const Quat& q) noexcept {
    return std::sqrt(length_sq(q));
}

[[nodiscard]] constexpr Quat conjugate(const Quat& q) noexcept {
    return glm::conjugate(q);
}

[[nodiscard]] inline Quat normalize(const Quat& q) noexcept {
    constexpr f32 kMinLenSq = 1e-12f;
    const f32 len_sq = length_sq(q);
    if (!std::isfinite(len_sq) || !(len_sq > kMinLenSq)) {
        return Quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
    return q * (1.0f / std::sqrt(len_sq));
}

[[nodiscard]] inline Quat inverse(const Quat& q) noexcept {
    constexpr f32 kMinLenSq = 1e-12f;
    const f32 len_sq = length_sq(q);
    if (!std::isfinite(len_sq) || !(len_sq > kMinLenSq)) {
        return Quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
    return conjugate(q) * (1.0f / len_sq);
}

// 15-multiply Rodrigues vector rotation by a unit quaternion.
[[nodiscard]] constexpr Vec3 rotate(const Quat& q, const Vec3& v) noexcept {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = 2.0f * glm::cross(u, v);
    return v + q.w * t + glm::cross(u, t);
}

[[nodiscard]] inline Quat quat_from_axis_angle(const Vec3& axis, f32 angle_rad) noexcept {
    const Vec3 n = safe_normalize(axis, Vec3{0.0f, 1.0f, 0.0f});
    const auto sc = sincos(0.5f * angle_rad);
    return normalize(Quat{sc.c, n.x * sc.s, n.y * sc.s, n.z * sc.s});
}

// Tait-Bryan (x = pitch, y = yaw, z = roll) radians matching GLM euler conventions.
[[nodiscard]] inline Quat quat_from_euler(const Vec3& pitch_yaw_roll_rad) noexcept {
    return Quat{pitch_yaw_roll_rad};
}

[[nodiscard]] inline Vec3 quat_to_euler(const Quat& q) noexcept {
    return glm::eulerAngles(normalize(q));
}

[[nodiscard]] inline Quat nlerp(const Quat& from, const Quat& to, f32 t) noexcept {
    const Quat a = normalize(from);
    Quat b = normalize(to);
    if (dot(a, b) < 0.0f) b = -b;
    return normalize(Quat{
        lerp(a.w, b.w, t),
        lerp(a.x, b.x, t),
        lerp(a.y, b.y, t),
        lerp(a.z, b.z, t),
    });
}

[[nodiscard]] inline Quat slerp(const Quat& from, const Quat& to, f32 t) noexcept {
    constexpr f32 kAlmostParallelDot = 0.9999f;
    const Quat a = normalize(from);
    Quat b = normalize(to);
    f32 cos_theta = dot(a, b);
    if (cos_theta < 0.0f) {
        b = -b;
        cos_theta = -cos_theta;
    }
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    if (cos_theta > kAlmostParallelDot) {
        return nlerp(a, b, t);
    }
    return normalize(glm::slerp(a, b, t));
}

[[nodiscard]] inline Quat shortest_arc(const Vec3& from, const Vec3& to) noexcept {
    const Vec3 a = safe_normalize(from, Vec3{0.0f, 0.0f, 1.0f});
    const Vec3 b = safe_normalize(to, Vec3{0.0f, 0.0f, 1.0f});
    const f32 d = glm::dot(a, b);
    constexpr f32 kParallelEps = 1e-6f;
    if (d >= 1.0f - kParallelEps) {
        return Quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
    if (d <= -1.0f + kParallelEps) {
        Vec3 ortho = glm::cross(Vec3{1.0f, 0.0f, 0.0f}, a);
        if (glm::dot(ortho, ortho) < kParallelEps) {
            ortho = glm::cross(Vec3{0.0f, 1.0f, 0.0f}, a);
        }
        const Vec3 axis = safe_normalize(ortho, Vec3{0.0f, 1.0f, 0.0f}, 0.0f);
        return Quat{0.0f, axis.x, axis.y, axis.z};
    }
    const Vec3 c = glm::cross(a, b);
    return normalize(Quat{1.0f + d, c.x, c.y, c.z});
}

} // namespace math

namespace core {

using ::Quat;

} // namespace core
