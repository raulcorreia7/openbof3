#pragma once

// Zero-prefix quaternion alias over GLM and thin math:: helpers.

#include <engine/core/math/scalar.hpp>
#include <engine/core/math/vector.hpp>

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

inline constexpr usize kQuatExpectedBytes = 16u;
static_assert(sizeof(Quat) == kQuatExpectedBytes && std::is_trivially_copyable_v<Quat>);

namespace core::math {

[[nodiscard]] constexpr f32 Dot(const Quat& a, const Quat& b) noexcept {
    return glm::dot(a, b);
}

[[nodiscard]] constexpr f32 LengthSq(const Quat& q) noexcept {
    return glm::dot(q, q);
}

[[nodiscard]] inline f32 Length(const Quat& q) noexcept {
    return std::sqrt(LengthSq(q));
}

[[nodiscard]] constexpr Quat Conjugate(const Quat& q) noexcept {
    return glm::conjugate(q);
}

[[nodiscard]] inline Quat Normalize(const Quat& q) noexcept {
    constexpr f32 kMinLenSq = 1e-12f;
    const f32 len_sq = LengthSq(q);
    if (!std::isfinite(len_sq) || !(len_sq > kMinLenSq)) {
        return Quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
    return q * (1.0f / std::sqrt(len_sq));
}

[[nodiscard]] inline Quat Inverse(const Quat& q) noexcept {
    constexpr f32 kMinLenSq = 1e-12f;
    const f32 len_sq = LengthSq(q);
    if (!std::isfinite(len_sq) || !(len_sq > kMinLenSq)) {
        return Quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
    return Conjugate(q) * (1.0f / len_sq);
}

// 15-multiply Rodrigues vector rotation by a unit quaternion.
[[nodiscard]] constexpr Vec3 Rotate(const Quat& q, const Vec3& v) noexcept {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = 2.0f * glm::cross(u, v);
    return v + q.w * t + glm::cross(u, t);
}

[[nodiscard]] inline Quat QuatFromAxisAngle(const Vec3& axis, f32 angle_rad) noexcept {
    const Vec3 n = SafeNormalize(axis, Vec3{0.0f, 1.0f, 0.0f});
    const auto sc = Sincos(0.5f * angle_rad);
    return Normalize(Quat{sc.c, n.x * sc.s, n.y * sc.s, n.z * sc.s});
}

// Tait-Bryan (x = pitch, y = yaw, z = roll) radians matching GLM euler conventions.
[[nodiscard]] inline Quat QuatFromEuler(const Vec3& pitch_yaw_roll_rad) noexcept {
    return Quat{pitch_yaw_roll_rad};
}

[[nodiscard]] inline Vec3 QuatToEuler(const Quat& q) noexcept {
    return glm::eulerAngles(Normalize(q));
}

[[nodiscard]] inline Quat Nlerp(const Quat& from, const Quat& to, f32 t) noexcept {
    const Quat a = Normalize(from);
    Quat b = Normalize(to);
    if (Dot(a, b) < 0.0f) b = -b;
    return Normalize(Quat{
        Lerp(a.w, b.w, t),
        Lerp(a.x, b.x, t),
        Lerp(a.y, b.y, t),
        Lerp(a.z, b.z, t),
    });
}

[[nodiscard]] inline Quat Slerp(const Quat& from, const Quat& to, f32 t) noexcept {
    constexpr f32 kAlmostParallelDot = 0.9999f;
    const Quat a = Normalize(from);
    Quat b = Normalize(to);
    f32 cos_theta = Dot(a, b);
    if (cos_theta < 0.0f) {
        b = -b;
        cos_theta = -cos_theta;
    }
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    if (cos_theta > kAlmostParallelDot) {
        return Nlerp(a, b, t);
    }
    return Normalize(glm::slerp(a, b, t));
}

[[nodiscard]] inline Quat ShortestArc(const Vec3& from, const Vec3& to) noexcept {
    const Vec3 a = SafeNormalize(from, Vec3{0.0f, 0.0f, 1.0f});
    const Vec3 b = SafeNormalize(to, Vec3{0.0f, 0.0f, 1.0f});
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
        const Vec3 axis = SafeNormalize(ortho, Vec3{0.0f, 1.0f, 0.0f}, 0.0f);
        return Quat{0.0f, axis.x, axis.y, axis.z};
    }
    const Vec3 c = glm::cross(a, b);
    return Normalize(Quat{1.0f + d, c.x, c.y, c.z});
}

} // namespace core::math

namespace core {

using ::Quat;

} // namespace core
