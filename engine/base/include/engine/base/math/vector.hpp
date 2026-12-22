#pragma once

// Zero-prefix vector aliases over GLM and thin math:: helpers (single GLM encapsulation boundary).

#include <engine/base/math/scalar.hpp>
#include <engine/base/scalars.hpp>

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

static_assert(sizeof(Vec2) == 8 && sizeof(Vec3) == 12 && sizeof(Vec4) == 16);
static_assert(sizeof(DVec2) == 16 && sizeof(DVec3) == 24 && sizeof(DVec4) == 32);
static_assert(sizeof(IVec2) == 8 && sizeof(IVec3) == 12 && sizeof(IVec4) == 16);
static_assert(sizeof(UVec2) == 8 && sizeof(UVec3) == 12 && sizeof(UVec4) == 16);
static_assert(sizeof(I16Vec2) == 4 && sizeof(I16Vec3) == 6 && sizeof(I64Vec2) == 16);
static_assert(std::is_trivially_copyable_v<Vec2> && std::is_trivially_copyable_v<Vec3> &&
              std::is_trivially_copyable_v<Vec4> && std::is_trivially_copyable_v<DVec2> &&
              std::is_trivially_copyable_v<DVec3> && std::is_trivially_copyable_v<DVec4> &&
              std::is_trivially_copyable_v<IVec2> && std::is_trivially_copyable_v<IVec3> &&
              std::is_trivially_copyable_v<IVec4> && std::is_trivially_copyable_v<UVec2> &&
              std::is_trivially_copyable_v<UVec3> && std::is_trivially_copyable_v<UVec4> &&
              std::is_trivially_copyable_v<I16Vec2> && std::is_trivially_copyable_v<I16Vec3> &&
              std::is_trivially_copyable_v<I64Vec2>);

namespace math {

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr T dot(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    return glm::dot(a, b);
}

template <typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<3, T, Q> cross(const glm::vec<3, T, Q>& a, const glm::vec<3, T, Q>& b) noexcept {
    return glm::cross(a, b);
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr T length_sq(const glm::vec<L, T, Q>& v) noexcept {
    return glm::dot(v, v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline T length(const glm::vec<L, T, Q>& v) noexcept {
    return glm::length(v);
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr T distance_sq(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    const auto d = a - b;
    return glm::dot(d, d);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline T distance(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    return glm::distance(a, b);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> safe_normalize(const glm::vec<L, T, Q>& v,
                                                      const glm::vec<L, T, Q>& fallback = glm::vec<L, T, Q>{T(0)},
                                                      T min_len_sq = T(1e-12)) noexcept {
    const T len_sq = glm::dot(v, v);
    if (!std::isfinite(len_sq) || !(len_sq > min_len_sq)) return fallback;
    return v * (T(1) / std::sqrt(len_sq));
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> normalize(const glm::vec<L, T, Q>& v) noexcept {
    return safe_normalize(v, glm::vec<L, T, Q>{T(0)}, T(0));
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> lerp(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b, T t) noexcept {
    return a + (b - a) * t;
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> min(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    return glm::min(a, b);
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> max(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) noexcept {
    return glm::max(a, b);
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> clamp(const glm::vec<L, T, Q>& v, const glm::vec<L, T, Q>& lo,
                                                const glm::vec<L, T, Q>& hi) noexcept {
    return glm::clamp(v, lo, hi);
}

template <glm::length_t L, typename T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> abs(const glm::vec<L, T, Q>& v) noexcept {
    return glm::abs(v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> round(const glm::vec<L, T, Q>& v) noexcept {
    return glm::round(v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> floor(const glm::vec<L, T, Q>& v) noexcept {
    return glm::floor(v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> ceil(const glm::vec<L, T, Q>& v) noexcept {
    return glm::ceil(v);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> reflect(const glm::vec<L, T, Q>& incident,
                                                  const glm::vec<L, T, Q>& normal) noexcept {
    return glm::reflect(incident, normal);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] constexpr glm::vec<L, T, Q> project(const glm::vec<L, T, Q>& v, const glm::vec<L, T, Q>& onto) noexcept {
    const T denom = glm::dot(onto, onto);
    if (!(denom > T(0))) return glm::vec<L, T, Q>{T(0)};
    return onto * (glm::dot(v, onto) / denom);
}

template <glm::length_t L, std::floating_point T, glm::qualifier Q>
[[nodiscard]] inline glm::vec<L, T, Q> fma(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b,
                                           const glm::vec<L, T, Q>& c) noexcept {
    return glm::fma(a, b, c);
}

} // namespace math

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
