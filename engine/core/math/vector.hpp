#pragma once

// Zero-prefix vector aliases over GLM and thin math:: helpers (single GLM encapsulation boundary).

#include <engine/core/math/scalar.hpp>
#include <engine/core/scalars.hpp>

#ifndef GLM_FORCE_RADIANS
  #define GLM_FORCE_RADIANS
#endif
#ifndef GLM_FORCE_DEPTH_ZERO_TO_ONE
  #define GLM_FORCE_DEPTH_ZERO_TO_ONE
#endif

#include <cmath>
#include <concepts>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/type_precision.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <type_traits>

using Vec2 = glm::vec2;
using Vec3 = glm::vec3;
using Vec4 = glm::vec4;

using DVec2 = glm::dvec2;
using DVec3 = glm::dvec3;
using DVec4 = glm::dvec4;

using IVec2 = glm::ivec2;
using IVec3 = glm::ivec3;
using IVec4 = glm::ivec4;

using UVec2 = glm::uvec2;
using UVec3 = glm::uvec3;
using UVec4 = glm::uvec4;

using I16Vec2 = glm::i16vec2;
using I16Vec3 = glm::i16vec3;
using I64Vec2 = glm::i64vec2;

namespace core::math::detail {
inline constexpr glm::length_t kVec3Dim = 3;
inline constexpr usize kI16Vec2Bytes = 4u;
inline constexpr usize kI16Vec3Bytes = 6u;
inline constexpr usize kVec2Bytes = 8u;
inline constexpr usize kVec3Bytes = 12u;
inline constexpr usize kVec4Bytes = 16u;
inline constexpr usize kDVec3Bytes = 24u;
inline constexpr usize kDVec4Bytes = 32u;
} // namespace core::math::detail

static_assert(sizeof(Vec2) == math::detail::kVec2Bytes && sizeof(Vec3) == math::detail::kVec3Bytes &&
              sizeof(Vec4) == math::detail::kVec4Bytes);
static_assert(sizeof(DVec2) == math::detail::kVec4Bytes && sizeof(DVec3) == math::detail::kDVec3Bytes &&
              sizeof(DVec4) == math::detail::kDVec4Bytes);
static_assert(sizeof(IVec2) == math::detail::kVec2Bytes && sizeof(IVec3) == math::detail::kVec3Bytes &&
              sizeof(IVec4) == math::detail::kVec4Bytes);
static_assert(sizeof(UVec2) == math::detail::kVec2Bytes && sizeof(UVec3) == math::detail::kVec3Bytes &&
              sizeof(UVec4) == math::detail::kVec4Bytes);
static_assert(sizeof(I16Vec2) == math::detail::kI16Vec2Bytes && sizeof(I16Vec3) == math::detail::kI16Vec3Bytes &&
              sizeof(I64Vec2) == math::detail::kVec4Bytes);
static_assert(std::is_trivially_copyable_v<Vec2> && std::is_trivially_copyable_v<Vec3> &&
              std::is_trivially_copyable_v<Vec4> && std::is_trivially_copyable_v<DVec2> &&
              std::is_trivially_copyable_v<DVec3> && std::is_trivially_copyable_v<DVec4> &&
              std::is_trivially_copyable_v<IVec2> && std::is_trivially_copyable_v<IVec3> &&
              std::is_trivially_copyable_v<IVec4> && std::is_trivially_copyable_v<UVec2> &&
              std::is_trivially_copyable_v<UVec3> && std::is_trivially_copyable_v<UVec4> &&
              std::is_trivially_copyable_v<I16Vec2> && std::is_trivially_copyable_v<I16Vec3> &&
              std::is_trivially_copyable_v<I64Vec2>);

namespace core::math {

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr T Dot(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    T acc{0};
    for (glm::length_t i = 0; i < L; ++i) {
        acc += a[i] * b[i];
    }
    return acc;
}

template <typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<math::detail::kVec3Dim, T, Q>
Cross(const glm::vec<math::detail::kVec3Dim, T, Q>& a, const glm::vec<math::detail::kVec3Dim, T, Q>& b) noexcept {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr T LengthSq(const glm::vec<L, T, Q>& v) noexcept {
    return Dot(v, v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline T Length(const glm::vec<L, T, Q>& v) noexcept {
    return glm::length(v);
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr T DistanceSq(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    const auto d = a - b;
    return Dot(d, d);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline T Distance(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    return glm::distance(a, b);
}

template <std::floating_point T> inline constexpr T kDefaultMinLenSq = T(1e-12);

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> SafeNormalize(const glm::vec<L, T, Q>& v,
                                                     const glm::vec<L, T, Q>& fallback = glm::vec<L, T, Q>{T(0)},
                                                     T min_len_sq = kDefaultMinLenSq<T>) noexcept {
    const T len_sq = glm::dot(v, v);
    if (!std::isfinite(len_sq) || !(len_sq > min_len_sq)) return fallback;
    return v * (T(1) / std::sqrt(len_sq));
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> Normalize(const glm::vec<L, T, Q>& v) noexcept {
    return SafeNormalize(v, glm::vec<L, T, Q>{T(0)}, T(0));
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> Lerp(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b, T t) noexcept {
    return a + (b - a) * t;
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> Min(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    return glm::min(a, b);
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> Max(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    return glm::max(a, b);
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> Clamp(const glm::vec<L, T, Q>& v, const glm::vec<L, T, Q>& lo,
                                                const glm::vec<L, T, Q>& hi) noexcept {
    return glm::clamp(v, lo, hi);
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> Abs(const glm::vec<L, T, Q>& v) noexcept {
    return glm::abs(v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> Round(const glm::vec<L, T, Q>& v) noexcept {
    return glm::round(v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> Floor(const glm::vec<L, T, Q>& v) noexcept {
    return glm::floor(v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> Ceil(const glm::vec<L, T, Q>& v) noexcept {
    return glm::ceil(v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> Reflect(const glm::vec<L, T, Q>& incident,
                                                  const glm::vec<L, T, Q>& normal) noexcept {
    return glm::reflect(incident, normal);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> Project(const glm::vec<L, T, Q>& v, const glm::vec<L, T, Q>& onto) noexcept {
    const T denom = glm::dot(onto, onto);
    if (!(denom > T(0))) return glm::vec<L, T, Q>{T(0)};
    return onto * (glm::dot(v, onto) / denom);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> Fma(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b,
                                           const glm::vec<L, T, Q>& c) noexcept {
    glm::vec<L, T, Q> out{};
    for (glm::length_t i = 0; i < L; ++i) {
        out[i] = std::fma(a[i], b[i], c[i]);
    }
    return out;
}

} // namespace core::math

namespace core {

using ::DVec2;
using ::DVec3;
using ::DVec4;
using ::I16Vec2;
using ::I16Vec3;
using ::I64Vec2;
using ::IVec2;
using ::IVec3;
using ::IVec4;
using ::UVec2;
using ::UVec3;
using ::UVec4;
using ::Vec2;
using ::Vec3;
using ::Vec4;

} // namespace core
