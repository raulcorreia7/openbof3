#pragma once

// Zero-dependency scalar math constants and floating-point helpers.

#include <engine/base/scalars.hpp>

#include <algorithm>
#include <cmath>
#include <concepts>
#include <numbers>

namespace math {

inline constexpr f32 kPi = std::numbers::pi_v<f32>;
inline constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
inline constexpr f32 kHalfPi = 0.5f * std::numbers::pi_v<f32>;

inline constexpr f64 kPiD = std::numbers::pi_v<f64>;
inline constexpr f64 kTwoPiD = 2.0 * std::numbers::pi_v<f64>;
inline constexpr f64 kHalfPiD = 0.5 * std::numbers::pi_v<f64>;

template <std::floating_point T> inline constexpr T kEpsilon = T(1e-9);
template <> inline constexpr f32 kEpsilon<f32> = 1e-5f;
template <> inline constexpr f64 kEpsilon<f64> = 1e-9;

template <std::floating_point T> struct SinCos {
    T s = T(0);
    T c = T(1);
};

// Pure constexpr comparison; returns false for NaN without depending on <cmath>.
template <std::floating_point T> [[nodiscard]] constexpr bool near_zero(T value, T eps = kEpsilon<T>) noexcept {
    return value >= -eps && value <= eps;
}

template <std::floating_point T> [[nodiscard]] constexpr bool nearly_equal(T a, T b, T eps = kEpsilon<T>) noexcept {
    return near_zero(a - b, eps);
}

template <std::floating_point T> [[nodiscard]] inline T sin(T x) noexcept {
    return std::sin(x);
}

template <std::floating_point T> [[nodiscard]] inline T cos(T x) noexcept {
    return std::cos(x);
}

template <std::floating_point T> [[nodiscard]] inline SinCos<T> sincos(T x) noexcept {
    return SinCos<T>{std::sin(x), std::cos(x)};
}

template <std::floating_point T> [[nodiscard]] inline T tan(T x) noexcept {
    return std::tan(x);
}

template <std::floating_point T> [[nodiscard]] inline T atan2(T y, T x) noexcept {
    return std::atan2(y, x);
}

template <std::floating_point T> [[nodiscard]] inline T sqrt(T x) noexcept {
    return std::sqrt(x);
}

template <std::floating_point T> [[nodiscard]] inline T rsqrt(T x) noexcept {
    return T(1) / std::sqrt(x);
}

template <std::floating_point T> [[nodiscard]] inline T safe_rsqrt(T x, T fallback = T(0)) noexcept {
    if (!std::isfinite(x) || !(x > T(0))) return fallback;
    return T(1) / std::sqrt(x);
}

template <typename T> [[nodiscard]] constexpr T clamp(T x, T lo, T hi) noexcept {
    return std::clamp(x, lo, hi);
}

template <std::floating_point T> [[nodiscard]] constexpr T saturate(T x) noexcept {
    if (!(x > T(0))) return T(0);
    if (!(x < T(1))) return T(1);
    return x;
}

template <std::floating_point T> [[nodiscard]] constexpr T lerp(T a, T b, T t) noexcept {
    return a + (b - a) * t;
}

template <std::floating_point T> [[nodiscard]] constexpr T inverse_lerp(T a, T b, T v) noexcept {
    const T span = b - a;
    if (near_zero(span, T(0))) return T(0);
    return (v - a) / span;
}

template <std::floating_point T> [[nodiscard]] constexpr T remap(T v, T in_lo, T in_hi, T out_lo, T out_hi) noexcept {
    return lerp(out_lo, out_hi, inverse_lerp(in_lo, in_hi, v));
}

template <std::floating_point T> [[nodiscard]] constexpr T smoothstep(T edge0, T edge1, T x) noexcept {
    const T t = saturate(inverse_lerp(edge0, edge1, x));
    return t * t * (T(3) - T(2) * t);
}

template <std::floating_point T> [[nodiscard]] constexpr T deg_to_rad(T deg) noexcept {
    return deg * (std::numbers::pi_v<T> / T(180));
}

template <std::floating_point T> [[nodiscard]] constexpr T rad_to_deg(T rad) noexcept {
    return rad * (T(180) / std::numbers::pi_v<T>);
}

// Wraps an angle in radians into [-pi, pi].
template <std::floating_point T> [[nodiscard]] inline T wrap_angle(T rad) noexcept {
    if (!std::isfinite(rad)) return T(0);
    return std::remainder(rad, T(2) * std::numbers::pi_v<T>);
}

template <std::floating_point T> [[nodiscard]] inline T lerp_angle_shortest(T a, T b, T t) noexcept {
    if (!std::isfinite(a) || !std::isfinite(b)) {
        return std::isfinite(b) ? b : T(0);
    }
    const T diff = std::remainder(b - a, T(2) * std::numbers::pi_v<T>);
    return a + diff * t;
}

template <std::floating_point T> [[nodiscard]] inline T fma(T a, T b, T c) noexcept {
    return std::fma(a, b, c);
}

} // namespace math

namespace core {

using math::kEpsilon;
using math::near_zero;
using math::nearly_equal;

} // namespace core
