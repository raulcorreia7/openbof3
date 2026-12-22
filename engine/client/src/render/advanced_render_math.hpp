#pragma once

#include <engine/client/advanced_render.hpp>

#include <algorithm>
#include <cmath>

namespace client::detail {

inline constexpr f32 kMinWorldSpan = 1e-3f;
inline constexpr f32 kMinLengthSq = 1e-12f;
inline constexpr f32 kMinRadiusSq = 1e-6f;
inline constexpr f32 kRayDirEps = 1e-7f;

[[nodiscard]] inline Vec3 normalize_safe(Vec3 v) noexcept {
    const f32 len_sq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (len_sq <= kMinLengthSq) return Vec3{0.0f, 1.0f, 0.0f};
    const f32 inv = 1.0f / std::sqrt(len_sq);
    return Vec3{v.x * inv, v.y * inv, v.z * inv};
}

[[nodiscard]] inline f32 dot3(Vec3 a, Vec3 b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] inline f32 clamp01(f32 v) noexcept {
    return std::clamp(v, 0.0f, 1.0f);
}

} // namespace client::detail
