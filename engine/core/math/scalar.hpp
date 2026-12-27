#pragma once

// Zero-dependency scalar math constants and floating-point helpers.

#include <engine/core/scalars.hpp>

#include <algorithm>
#include <cmath>
#include <concepts>
#include <numbers>

namespace core::math {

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
template <std::floating_point T> [[nodiscard]] constexpr bool NearZero(T value, T eps = kEpsilon<T>) noexcept {
    return value >= -eps && value <= eps;
}

template <std::floating_point T> [[nodiscard]] constexpr bool NearlyEqual(T a, T b, T eps = kEpsilon<T>) noexcept {
    return NearZero(a - b, eps);
}

template <std::floating_point T> [[nodiscard]] inline T Sin(T x) noexcept {
    return std::sin(x);
}

template <std::floating_point T> [[nodiscard]] inline T Cos(T x) noexcept {
    return std::cos(x);
}

template <std::floating_point T> [[nodiscard]] inline SinCos<T> Sincos(T x) noexcept {
    return SinCos<T>{std::sin(x), std::cos(x)};
}

template <std::floating_point T> [[nodiscard]] inline T Tan(T x) noexcept {
    return std::tan(x);
}

template <std::floating_point T> [[nodiscard]] inline T Atan2(T y, T x) noexcept {
    return std::atan2(y, x);
}

template <std::floating_point T> [[nodiscard]] inline T Sqrt(T x) noexcept {
    return std::sqrt(x);
}

template <std::floating_point T> [[nodiscard]] inline T Rsqrt(T x) noexcept {
    return T(1) / std::sqrt(x);
}

template <std::floating_point T> [[nodiscard]] inline T SafeRsqrt(T x, T fallback = T(0)) noexcept {
    if (!std::isfinite(x) || !(x > T(0))) return fallback;
    return T(1) / std::sqrt(x);
}

template <typename T> [[nodiscard]] constexpr T Clamp(T x, T lo, T hi) noexcept {
    return std::clamp(x, lo, hi);
}

template <std::floating_point T> [[nodiscard]] constexpr T Saturate(T x) noexcept {
    if (!(x > T(0))) return T(0);
    if (!(x < T(1))) return T(1);
    return x;
}

template <std::floating_point T> [[nodiscard]] constexpr T Lerp(T a, T b, T t) noexcept {
    return a + (b - a) * t;
}

template <std::floating_point T> [[nodiscard]] constexpr T InverseLerp(T a, T b, T v) noexcept {
    const T span = b - a;
    if (NearZero(span, T(0))) return T(0);
    return (v - a) / span;
}

template <std::floating_point T> [[nodiscard]] constexpr T Remap(T v, T in_lo, T in_hi, T out_lo, T out_hi) noexcept {
    return Lerp(out_lo, out_hi, InverseLerp(in_lo, in_hi, v));
}

template <std::floating_point T> [[nodiscard]] constexpr T Smoothstep(T edge0, T edge1, T x) noexcept {
    constexpr T kHermiteCubicCoeff = T(3);
    const T t = Saturate(InverseLerp(edge0, edge1, x));
    return t * t * (kHermiteCubicCoeff - T(2) * t);
}

template <std::floating_point T> [[nodiscard]] constexpr T DegToRad(T deg) noexcept {
    constexpr T kDegreesPerHalfTurn = T(180);
    return deg * (std::numbers::pi_v<T> / kDegreesPerHalfTurn);
}

template <std::floating_point T> [[nodiscard]] constexpr T RadToDeg(T rad) noexcept {
    constexpr T kDegreesPerHalfTurn = T(180);
    return rad * (kDegreesPerHalfTurn / std::numbers::pi_v<T>);
}

// Wraps an angle in radians into [-pi, pi].
template <std::floating_point T> [[nodiscard]] inline T WrapAngle(T rad) noexcept {
    if (!std::isfinite(rad)) return T(0);
    return std::remainder(rad, T(2) * std::numbers::pi_v<T>);
}

template <std::floating_point T> [[nodiscard]] inline T LerpAngleShortest(T a, T b, T t) noexcept {
    if (!std::isfinite(a) || !std::isfinite(b)) {
        return std::isfinite(b) ? b : T(0);
    }
    const T diff = std::remainder(b - a, T(2) * std::numbers::pi_v<T>);
    return a + diff * t;
}

template <std::floating_point T> [[nodiscard]] inline T Fma(T a, T b, T c) noexcept {
    return std::fma(a, b, c);
}

template <std::floating_point T> [[nodiscard]] inline i32 RoundI32(T x) noexcept {
    return static_cast<i32>(std::llround(x));
}

template <std::floating_point T> [[nodiscard]] inline i64 RoundI64(T x) noexcept {
    return static_cast<i64>(std::llround(x));
}

template <std::floating_point T> [[nodiscard]] inline i32 FloorI32(T x) noexcept {
    return static_cast<i32>(std::floor(x));
}

} // namespace core::math

namespace core {

using math::kEpsilon;
using math::NearlyEqual;
using math::NearZero;

} // namespace core

namespace math = core::math;
