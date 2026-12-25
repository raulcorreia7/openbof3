#include <engine/client/pixel_aa.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

constexpr f32 kMaxSubpixelBias = 0.5f;
constexpr f32 kUnitWeight = 1.0f;
constexpr f32 kZeroWeight = 0.0f;

[[nodiscard]] f32 SanitizeFinite(f32 value, f32 fallback) noexcept {
    return std::isfinite(value) ? value : fallback;
}

} // namespace

PixelAaConfig SanitizePixelAaConfig(const PixelAaConfig& config) noexcept {
    PixelAaConfig out = config;
    out.texel_sharpness = std::clamp(SanitizeFinite(config.texel_sharpness, kDefaultPixelAaSharpness),
                                     kMinPixelAaSharpness, kMaxPixelAaSharpness);
    out.scale_factor =
        std::clamp(SanitizeFinite(config.scale_factor, kDefaultPixelAaScale), kMinPixelAaScale, kMaxPixelAaScale);
    out.subpixel_bias = std::clamp(SanitizeFinite(config.subpixel_bias, 0.0f), -kMaxSubpixelBias, kMaxSubpixelBias);
    return out;
}

PixelAaKernelParams ComputePixelAaParams(const PixelAaConfig& config, f32 src_size_px, f32 dst_size_px) noexcept {
    const PixelAaConfig safe = SanitizePixelAaConfig(config);
    PixelAaKernelParams params{};
    params.mode = safe.mode;
    params.subpixel_bias = safe.subpixel_bias;

    const f32 src = std::max(kUnitWeight, SanitizeFinite(src_size_px, kUnitWeight));
    const f32 dst = std::max(kUnitWeight, SanitizeFinite(dst_size_px, kUnitWeight)) * safe.scale_factor;
    const f32 ratio = std::max(kPixelAaMinTexelsPerPixel, src / dst);
    params.texels_per_pixel = ratio;

    const f32 nearest_int = std::round(dst / src);
    const bool integer_scale =
        nearest_int >= kUnitWeight && std::abs((dst / src) - nearest_int) <= kPixelAaBypassThreshold;

    if (safe.mode == PixelAaMode::Nearest || (safe.mode == PixelAaMode::SubpixelSharp && integer_scale)) {
        params.bypass_to_nearest = true;
        params.half_width = kPixelAaHalfTexel;
        params.slope = kUnitWeight;
        params.edge_clamp_min = kPixelAaHalfTexel / src;
        params.edge_clamp_max = kUnitWeight - (kPixelAaHalfTexel / src);
        return params;
    }

    const f32 sharpness_mul =
        safe.mode == PixelAaMode::BilinearSoft ? kUnitWeight : (kUnitWeight + safe.texel_sharpness);
    params.half_width = std::clamp(ratio * kPixelAaHalfTexel, kPixelAaMinTexelsPerPixel, kPixelAaHalfTexel);
    params.slope = std::max(kUnitWeight, sharpness_mul / std::max(ratio, kPixelAaMinTexelsPerPixel));
    params.edge_clamp_min = kPixelAaHalfTexel / src;
    params.edge_clamp_max = kUnitWeight - (kPixelAaHalfTexel / src);
    params.bypass_to_nearest = false;
    return params;
}

f32 SamplePixelAaCoord(f32 uv_coord, f32 tex_size_px, const PixelAaKernelParams& params) noexcept {
    if (!std::isfinite(uv_coord) || !std::isfinite(tex_size_px) || tex_size_px <= kZeroWeight) {
        return kZeroWeight;
    }
    const f32 clamped_uv = std::clamp(uv_coord, kZeroWeight, kUnitWeight);
    const f32 texel_pos = (clamped_uv * tex_size_px) - kPixelAaHalfTexel + params.subpixel_bias;
    const f32 base = std::floor(texel_pos);
    const f32 frac = texel_pos - base;

    f32 remapped_frac = frac;
    if (params.bypass_to_nearest || params.mode == PixelAaMode::Nearest) {
        remapped_frac = frac >= kPixelAaHalfTexel ? kUnitWeight : kZeroWeight;
    } else if (params.mode == PixelAaMode::SubpixelSharp) {
        const f32 half_band = std::clamp(params.half_width, kPixelAaMinTexelsPerPixel, kPixelAaHalfTexel);
        const f32 low = kPixelAaHalfTexel - half_band;
        const f32 high = kPixelAaHalfTexel + half_band;
        if (frac <= low) {
            remapped_frac = kZeroWeight;
        } else if (frac >= high) {
            remapped_frac = kUnitWeight;
        } else {
            const f32 t = (frac - low) / std::max(kPixelAaMinTexelsPerPixel, high - low);
            const f32 shaped =
                kPixelAaHalfTexel + ((t - kPixelAaHalfTexel) * std::max(kUnitWeight, params.slope * half_band * 2.0f));
            remapped_frac = std::clamp(shaped, kZeroWeight, kUnitWeight);
        }
    }

    const f32 result = (base + remapped_frac + kPixelAaHalfTexel) / tex_size_px;
    if (params.edge_clamp_max > params.edge_clamp_min) {
        return std::clamp(result, params.edge_clamp_min, params.edge_clamp_max);
    }
    return std::clamp(result, kZeroWeight, kUnitWeight);
}

std::array<f32, 2> ComputePixelAaTapWeights(f32 frac_offset, const PixelAaKernelParams& params) noexcept {
    const f32 safe_frac = std::clamp(SanitizeFinite(frac_offset, kZeroWeight), kZeroWeight, kUnitWeight);
    if (params.bypass_to_nearest || params.mode == PixelAaMode::Nearest) {
        return safe_frac >= kPixelAaHalfTexel ? std::array<f32, 2>{kZeroWeight, kUnitWeight}
                                              : std::array<f32, 2>{kUnitWeight, kZeroWeight};
    }
    f32 w1 = safe_frac;
    if (params.mode == PixelAaMode::SubpixelSharp) {
        const f32 centered = (safe_frac - kPixelAaHalfTexel) * std::max(kUnitWeight, params.slope);
        w1 = std::clamp(kPixelAaHalfTexel + centered, kZeroWeight, kUnitWeight);
    }
    return {kUnitWeight - w1, w1};
}

} // namespace client
