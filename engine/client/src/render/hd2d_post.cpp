#include <engine/client/hd2d_post.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

constexpr f32 kMinExposureEv = -8.0f;
constexpr f32 kMaxExposureEv = 8.0f;
constexpr f32 kMaxContrast = 2.0f;
constexpr f32 kMaxSaturation = 2.0f;
constexpr f32 kMaxBlurPx = 32.0f;
constexpr f32 kMaxBloomIntensity = 4.0f;
constexpr f32 kUnitMax = 1.0f;
constexpr f32 kHalfScale = 0.5f;
constexpr u32 kMinTargetDimPx = 1u;
constexpr f32 kBalancedBloomIntensity = 0.22f;
constexpr f32 kCinematicBloomIntensity = 0.42f;
constexpr f32 kCinematicBloomScatter = 0.78f;
constexpr f32 kCinematicDofBlurPx = 10.0f;
constexpr f32 kCinematicVignetteIntensity = 0.30f;
constexpr f32 kCinematicSaturation = 1.08f;
constexpr f32 kCinematicContrast = 1.06f;
constexpr f32 kHandheldCasSharpness = 0.45f;
constexpr u32 kLowPowerBloomMips = 2u;

[[nodiscard]] f32 ClampFinite(f32 value, f32 lo, f32 hi, f32 fallback) noexcept {
    if (!std::isfinite(value)) return fallback;
    return std::clamp(value, lo, hi);
}

[[nodiscard]] u32 HalfDim(u32 dim) noexcept {
    return std::max(kMinTargetDimPx, (dim + 1u) / 2u);
}

} // namespace

StrView Hd2dPresetName(Hd2dPresetId id) noexcept {
    switch (id) {
    case Hd2dPresetId::ClassicCrisp:
        return "classic_crisp";
    case Hd2dPresetId::Hd2dBalanced:
        return "hd2d_balanced";
    case Hd2dPresetId::Hd2dCinematic:
        return "hd2d_cinematic";
    case Hd2dPresetId::HandheldLowPower:
        return "handheld_low_power";
    }
    return "classic_crisp";
}

StrView Hd2dTonemapModeName(Hd2dTonemapMode mode) noexcept {
    switch (mode) {
    case Hd2dTonemapMode::Neutral:
        return "neutral";
    case Hd2dTonemapMode::Agx:
        return "agx";
    case Hd2dTonemapMode::Aces:
        return "aces";
    }
    return "neutral";
}

Hd2dPostConfig MakeHd2dPostPreset(Hd2dPresetId id) noexcept {
    Hd2dPostConfig cfg{};
    switch (id) {
    case Hd2dPresetId::ClassicCrisp:
        cfg.bloom.enabled = false;
        cfg.dof.enabled = false;
        cfg.tonemap.mode = Hd2dTonemapMode::Neutral;
        cfg.cas.enabled = true;
        cfg.cas.sharpness = kDefaultCasSharpness;
        cfg.vignette.enabled = false;
        break;
    case Hd2dPresetId::Hd2dBalanced:
        cfg.bloom.enabled = true;
        cfg.bloom.intensity = kBalancedBloomIntensity;
        cfg.dof.enabled = true;
        cfg.tonemap.mode = Hd2dTonemapMode::Agx;
        cfg.cas.enabled = true;
        cfg.vignette.enabled = true;
        break;
    case Hd2dPresetId::Hd2dCinematic:
        cfg.bloom.enabled = true;
        cfg.bloom.intensity = kCinematicBloomIntensity;
        cfg.bloom.scatter = kCinematicBloomScatter;
        cfg.bloom.mip_count = kMaxBloomMipCount;
        cfg.dof.enabled = true;
        cfg.dof.max_blur_px = kCinematicDofBlurPx;
        cfg.tonemap.mode = Hd2dTonemapMode::Aces;
        cfg.tonemap.contrast = kCinematicContrast;
        cfg.tonemap.saturation = kCinematicSaturation;
        cfg.cas.enabled = true;
        cfg.vignette.enabled = true;
        cfg.vignette.intensity = kCinematicVignetteIntensity;
        break;
    case Hd2dPresetId::HandheldLowPower:
        cfg.bloom.enabled = true;
        cfg.bloom.mip_count = kLowPowerBloomMips;
        cfg.dof.enabled = false;
        cfg.tonemap.mode = Hd2dTonemapMode::Neutral;
        cfg.cas.enabled = true;
        cfg.cas.sharpness = kHandheldCasSharpness;
        cfg.vignette.enabled = false;
        break;
    }
    return cfg;
}

Hd2dPostConfig SanitizeHd2dPostConfig(const Hd2dPostConfig& config) noexcept {
    Hd2dPostConfig out = config;
    out.bloom.threshold_ev =
        ClampFinite(config.bloom.threshold_ev, kMinExposureEv, kMaxExposureEv, kDefaultBloomThresholdEv);
    out.bloom.intensity = ClampFinite(config.bloom.intensity, 0.0f, kMaxBloomIntensity, kDefaultBloomIntensity);
    out.bloom.scatter = ClampFinite(config.bloom.scatter, 0.0f, kUnitMax, kDefaultBloomScatter);
    out.bloom.mip_count = std::clamp(config.bloom.mip_count, 1u, kMaxBloomMipCount);

    out.dof.focus_center_y = ClampFinite(config.dof.focus_center_y, 0.0f, kUnitMax, kDefaultDofFocusCenterY);
    out.dof.focus_band_half_height =
        ClampFinite(config.dof.focus_band_half_height, 0.0f, kHalfScale, kDefaultDofBandHalfHeight);
    out.dof.falloff_width = ClampFinite(config.dof.falloff_width, 0.0f, kUnitMax, kDefaultDofFalloffWidth);
    out.dof.max_blur_px = ClampFinite(config.dof.max_blur_px, 0.0f, kMaxBlurPx, kDefaultDofMaxBlurPx);

    out.tonemap.exposure_ev = ClampFinite(config.tonemap.exposure_ev, kMinExposureEv, kMaxExposureEv, 0.0f);
    out.tonemap.contrast = ClampFinite(config.tonemap.contrast, 0.0f, kMaxContrast, kDefaultTonemapContrast);
    out.tonemap.saturation = ClampFinite(config.tonemap.saturation, 0.0f, kMaxSaturation, kDefaultTonemapSaturation);

    out.cas.sharpness = ClampFinite(config.cas.sharpness, 0.0f, kUnitMax, kDefaultCasSharpness);
    out.vignette.intensity = ClampFinite(config.vignette.intensity, 0.0f, kUnitMax, kDefaultVignetteIntensity);
    out.vignette.roundness = ClampFinite(config.vignette.roundness, 0.0f, kUnitMax, kDefaultVignetteRoundness);
    out.vignette.smoothness = ClampFinite(config.vignette.smoothness, 0.0f, kUnitMax, kDefaultVignetteSmoothness);
    return out;
}

Hd2dPassPlan PlanHd2dPasses(const Hd2dPostConfig& config, u32 width_px, u32 height_px) noexcept {
    Hd2dPassPlan plan{};
    plan.source_width_px = width_px;
    plan.source_height_px = height_px;
    if (width_px == 0u || height_px == 0u) return plan;

    const Hd2dPostConfig safe = SanitizeHd2dPostConfig(config);
    const u32 half_w = HalfDim(width_px);
    const u32 half_h = HalfDim(height_px);

    if (safe.bloom.enabled && safe.bloom.intensity > 0.0f) {
        plan.passes.push_back(Hd2dPassDesc{
            Hd2dPassKind::BloomExtract,
            "hd2d_bloom_extract",
            "post_bloom_extract",
            half_w,
            half_h,
            true,
            safe.bloom.threshold_ev,
            safe.bloom.intensity,
            safe.bloom.scatter,
            static_cast<f32>(safe.bloom.mip_count),
        });
        plan.passes.push_back(Hd2dPassDesc{
            Hd2dPassKind::BloomBlur,
            "hd2d_bloom_blur",
            "post_bloom_blur",
            half_w,
            half_h,
            true,
            safe.bloom.scatter,
            static_cast<f32>(safe.bloom.mip_count),
            0.0f,
            0.0f,
        });
    }

    if (safe.dof.enabled && safe.dof.max_blur_px > 0.0f) {
        plan.passes.push_back(Hd2dPassDesc{
            Hd2dPassKind::TiltShiftDof,
            "hd2d_tilt_shift_dof",
            "post_tilt_shift_dof",
            width_px,
            height_px,
            true,
            safe.dof.focus_center_y,
            safe.dof.focus_band_half_height,
            safe.dof.falloff_width,
            safe.dof.max_blur_px,
        });
    }

    plan.passes.push_back(Hd2dPassDesc{
        Hd2dPassKind::Tonemap,
        "hd2d_tonemap",
        Hd2dTonemapModeName(safe.tonemap.mode),
        width_px,
        height_px,
        true,
        safe.tonemap.exposure_ev,
        safe.tonemap.contrast,
        safe.tonemap.saturation,
        static_cast<f32>(static_cast<u8>(safe.tonemap.mode)),
    });

    if (safe.cas.enabled && safe.cas.sharpness > 0.0f) {
        plan.passes.push_back(Hd2dPassDesc{
            Hd2dPassKind::CasSharpen,
            "hd2d_cas_sharpen",
            "post_cas",
            width_px,
            height_px,
            false,
            safe.cas.sharpness,
            0.0f,
            0.0f,
            0.0f,
        });
    }

    if (safe.vignette.enabled && safe.vignette.intensity > 0.0f) {
        plan.passes.push_back(Hd2dPassDesc{
            Hd2dPassKind::Vignette,
            "hd2d_vignette",
            "post_vignette",
            width_px,
            height_px,
            false,
            safe.vignette.intensity,
            safe.vignette.roundness,
            safe.vignette.smoothness,
            0.0f,
        });
    }

    return plan;
}

} // namespace client
