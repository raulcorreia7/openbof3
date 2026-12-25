#pragma once

// Subpixel-sharp pixel-art anti-aliasing parameters and sampling kernel helpers.
// Pure value math with zero heap allocations.

#include <engine/core/scalars.hpp>

#include <array>

namespace client {

using core::f32;
using core::u8;

inline constexpr f32 kDefaultPixelAaSharpness = 1.0f;
inline constexpr f32 kMinPixelAaSharpness = 0.0f;
inline constexpr f32 kMaxPixelAaSharpness = 4.0f;
inline constexpr f32 kDefaultPixelAaScale = 1.0f;
inline constexpr f32 kMinPixelAaScale = 0.125f;
inline constexpr f32 kMaxPixelAaScale = 16.0f;
inline constexpr f32 kPixelAaHalfTexel = 0.5f;
inline constexpr f32 kPixelAaMinTexelsPerPixel = 1e-4f;
inline constexpr f32 kPixelAaBypassThreshold = 0.001f;

enum class PixelAaMode : u8 {
    Nearest = 0,
    SubpixelSharp,
    BilinearSoft,
};

struct PixelAaConfig {
    PixelAaMode mode = PixelAaMode::SubpixelSharp;
    f32 texel_sharpness = kDefaultPixelAaSharpness;
    f32 scale_factor = kDefaultPixelAaScale;
    f32 subpixel_bias = 0.0f;
    bool preserve_gamma_linear = true;
};

struct PixelAaKernelParams {
    PixelAaMode mode = PixelAaMode::SubpixelSharp;
    f32 texels_per_pixel = 1.0f;
    f32 half_width = kPixelAaHalfTexel;
    f32 slope = 1.0f;
    f32 edge_clamp_min = 0.0f;
    f32 edge_clamp_max = 1.0f;
    f32 subpixel_bias = 0.0f;
    bool bypass_to_nearest = false;
};

[[nodiscard]] PixelAaConfig SanitizePixelAaConfig(const PixelAaConfig& config) noexcept;

// Computes anti-aliasing kernel parameters from source texture and destination viewport dimensions.
[[nodiscard]] PixelAaKernelParams ComputePixelAaParams(const PixelAaConfig& config, f32 src_size_px,
                                                       f32 dst_size_px) noexcept;

// Remaps a normalized UV coordinate [0, 1] into a subpixel-sharp sample coordinate in [0, 1].
[[nodiscard]] f32 SamplePixelAaCoord(f32 uv_coord, f32 tex_size_px, const PixelAaKernelParams& params) noexcept;

// Computes normalized two-tap filter weights [w0, w1] summing to 1.0 for a fractional texel offset.
[[nodiscard]] std::array<f32, 2> ComputePixelAaTapWeights(f32 frac_offset, const PixelAaKernelParams& params) noexcept;

} // namespace client
