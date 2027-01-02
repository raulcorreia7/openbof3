#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/settings/settings.hpp>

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
constexpr f32 kPercentToScale = 0.01f;
constexpr f32 kBloomSubtleIntensity = 0.14f;
constexpr f32 kBloomBalancedIntensity = 0.22f;
constexpr f32 kBloomStrongIntensity = 0.34f;
constexpr f32 kMinBaseLightScale = 0.50f;
constexpr f32 kMaxBaseLightScale = 1.00f;
constexpr f32 kDefaultBaseLightScale = 1.00f;
constexpr f32 kMinLightIntensityScale = 0.25f;
constexpr f32 kMaxLightIntensityScale = 3.00f;
constexpr f32 kDefaultLightIntensityScale = 0.65f;
constexpr f32 kMinLightReachScale = 0.25f;
constexpr f32 kMaxLightReachScale = 2.50f;
constexpr f32 kDefaultLightReachScale = 0.80f;
constexpr f32 kMinShadowStrengthScale = 0.00f;
constexpr f32 kMaxShadowStrengthScale = 2.50f;
constexpr f32 kDefaultShadowStrengthScale = 0.55f;
constexpr u8 kMaxHdrModeU8 = static_cast<u8>(settings::HdrMode::On);
constexpr u8 kMaxColorGradeU8 = static_cast<u8>(settings::kMaxColorGradeMode);
constexpr u8 kMaxOcclusionRevealU8 = static_cast<u8>(settings::kMaxOcclusionReveal);

[[nodiscard]] f32 ClampFinite(f32 value, f32 lo, f32 hi, f32 fallback) noexcept {
    if (!std::isfinite(value)) return fallback;
    return std::clamp(value, lo, hi);
}

[[nodiscard]] u32 DownsampleDim(u32 dim, u32 divisor) noexcept {
    const u32 safe_div = std::max(kMinTargetDimPx, divisor);
    return std::max(kMinTargetDimPx, (dim + safe_div - 1u) / safe_div);
}

[[nodiscard]] LightingQuality ClampLightingQuality(LightingQuality value, LightingQuality max_allowed) noexcept {
    const u8 raw = std::min(static_cast<u8>(value), static_cast<u8>(max_allowed));
    return static_cast<LightingQuality>(raw);
}

[[nodiscard]] EffectIntensity ClampEffectIntensity(EffectIntensity value, EffectIntensity max_allowed) noexcept {
    const u8 raw = std::min(static_cast<u8>(value), static_cast<u8>(max_allowed));
    return static_cast<EffectIntensity>(raw);
}

void SetAllEffects(Hd2dPostConfig& cfg, LightingQuality lighting, EffectIntensity fx) noexcept {
    cfg.radiance_cascades = lighting;
    cfg.soft_shadows = lighting;
    cfg.ambient_occlusion = lighting;
    cfg.bloom_tier = fx;
    cfg.depth_of_field_tier = fx;
    cfg.depth_fog = fx;
    cfg.rim_lighting = fx;
    cfg.light_shafts = fx;
    cfg.surface_sheen = fx;
    cfg.water_effects = fx;
    cfg.scene_detail = fx;
    cfg.status_aura_fx = fx;
}

void ClampAllEffects(Hd2dPostConfig& cfg, LightingQuality max_lighting, EffectIntensity max_fx) noexcept {
    cfg.radiance_cascades = ClampLightingQuality(cfg.radiance_cascades, max_lighting);
    cfg.soft_shadows = ClampLightingQuality(cfg.soft_shadows, max_lighting);
    cfg.ambient_occlusion = ClampLightingQuality(cfg.ambient_occlusion, max_lighting);
    cfg.bloom_tier = ClampEffectIntensity(cfg.bloom_tier, max_fx);
    cfg.depth_of_field_tier = ClampEffectIntensity(cfg.depth_of_field_tier, max_fx);
    cfg.depth_fog = ClampEffectIntensity(cfg.depth_fog, max_fx);
    cfg.rim_lighting = ClampEffectIntensity(cfg.rim_lighting, max_fx);
    cfg.light_shafts = ClampEffectIntensity(cfg.light_shafts, max_fx);
    cfg.surface_sheen = ClampEffectIntensity(cfg.surface_sheen, max_fx);
    cfg.water_effects = ClampEffectIntensity(cfg.water_effects, max_fx);
    cfg.scene_detail = ClampEffectIntensity(cfg.scene_detail, max_fx);
    cfg.contact_shadows = ClampEffectIntensity(cfg.contact_shadows, max_fx);
    cfg.pbr_shading = ClampEffectIntensity(cfg.pbr_shading, max_fx);
    cfg.pbr_micro_relief = ClampEffectIntensity(cfg.pbr_micro_relief, max_fx);
    cfg.status_aura_fx = ClampEffectIntensity(cfg.status_aura_fx, max_fx);
}

[[nodiscard]] LightingQuality IntToLightingQuality(core::i32 value) noexcept {
    const core::i32 clamped = std::clamp(value, 0, static_cast<core::i32>(LightingQuality::Ultra));
    return static_cast<LightingQuality>(static_cast<u8>(clamped));
}

[[nodiscard]] EffectIntensity IntToEffectIntensity(core::i32 value) noexcept {
    const core::i32 clamped = std::clamp(value, 0, static_cast<core::i32>(EffectIntensity::Strong));
    return static_cast<EffectIntensity>(static_cast<u8>(clamped));
}

[[nodiscard]] Hd2dTonemapMode MapSettingsTonemapMode(core::i32 mode) noexcept {
    switch (static_cast<settings::TonemapMode>(mode)) {
    case settings::TonemapMode::None:
        return Hd2dTonemapMode::None;
    case settings::TonemapMode::Reinhard:
        return Hd2dTonemapMode::Reinhard;
    case settings::TonemapMode::Aces:
        return Hd2dTonemapMode::Aces;
    case settings::TonemapMode::Agx:
        return Hd2dTonemapMode::Agx;
    case settings::TonemapMode::PbrNeutral:
        return Hd2dTonemapMode::Neutral;
    }
    return Hd2dTonemapMode::None;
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
    case Hd2dPresetId::Diorama:
        return "diorama";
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
    case Hd2dTonemapMode::None:
        return "none";
    case Hd2dTonemapMode::Reinhard:
        return "reinhard";
    }
    return "neutral";
}

Hd2dPostConfig MakeHd2dPostPreset(Hd2dPresetId id) noexcept {
    Hd2dPostConfig cfg{};
    switch (id) {
    case Hd2dPresetId::ClassicCrisp:
        cfg.precise_geometry = false;
        cfg.bloom.enabled = false;
        cfg.dof.enabled = false;
        cfg.tonemap.mode = Hd2dTonemapMode::Neutral;
        cfg.cas.enabled = true;
        cfg.cas.sharpness = kDefaultCasSharpness;
        cfg.vignette.enabled = false;
        SetAllEffects(cfg, LightingQuality::Off, EffectIntensity::Off);
        break;
    case Hd2dPresetId::Hd2dBalanced:
        cfg.bloom.enabled = true;
        cfg.bloom.intensity = kBalancedBloomIntensity;
        cfg.dof.enabled = true;
        cfg.tonemap.mode = Hd2dTonemapMode::Neutral;
        cfg.cas.enabled = true;
        cfg.vignette.enabled = true;
        cfg.modern_lighting = true;
        cfg.modern_shadows = true;
        cfg.light_intensity_scale = 1.0f;
        cfg.light_reach_scale = 1.0f;
        cfg.shadow_strength_scale = 1.0f;
        SetAllEffects(cfg, LightingQuality::High, EffectIntensity::Balanced);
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
        cfg.modern_lighting = true;
        cfg.modern_shadows = true;
        SetAllEffects(cfg, LightingQuality::Ultra, EffectIntensity::Strong);
        break;
    case Hd2dPresetId::HandheldLowPower:
        cfg.bloom.enabled = true;
        cfg.bloom.mip_count = kLowPowerBloomMips;
        cfg.dof.enabled = false;
        cfg.tonemap.mode = Hd2dTonemapMode::Neutral;
        cfg.cas.enabled = true;
        cfg.cas.sharpness = kHandheldCasSharpness;
        cfg.vignette.enabled = false;
        cfg.modern_lighting = true;
        cfg.modern_shadows = true;
        SetAllEffects(cfg, LightingQuality::Low, EffectIntensity::Subtle);
        cfg.depth_of_field_tier = EffectIntensity::Off;
        cfg.light_shafts = EffectIntensity::Off;
        cfg.surface_sheen = EffectIntensity::Off;
        break;
    case Hd2dPresetId::Diorama:
        cfg.bloom.enabled = true;
        cfg.bloom.intensity = kBalancedBloomIntensity;
        cfg.dof.enabled = true;
        cfg.tonemap.mode = Hd2dTonemapMode::Neutral;
        cfg.cas.enabled = true;
        cfg.vignette.enabled = true;
        cfg.diorama_details = true;
        cfg.modern_lighting = true;
        cfg.modern_shadows = true;
        SetAllEffects(cfg, LightingQuality::High, EffectIntensity::Balanced);
        break;
    }
    return cfg;
}

Hd2dPostConfig BuildHd2dPostConfigFromSettings(const settings::VideoSettings& video) noexcept {
    Hd2dPostConfig cfg{};
    cfg.vignette.enabled = false;
    cfg.light_shafts = EffectIntensity::Off;

    cfg.bloom_tier = IntToEffectIntensity(video.bloom);
    switch (cfg.bloom_tier) {
    case EffectIntensity::Off:
        cfg.bloom.enabled = false;
        cfg.bloom.intensity = 0.0f;
        break;
    case EffectIntensity::Subtle:
        cfg.bloom.enabled = true;
        cfg.bloom.intensity = kBloomSubtleIntensity;
        break;
    case EffectIntensity::Balanced:
        cfg.bloom.enabled = true;
        cfg.bloom.intensity = kBloomBalancedIntensity;
        break;
    case EffectIntensity::Strong:
        cfg.bloom.enabled = true;
        cfg.bloom.intensity = kBloomStrongIntensity;
        break;
    }

    cfg.depth_of_field_tier = IntToEffectIntensity(video.depth_of_field);
    cfg.dof.enabled = (cfg.depth_of_field_tier != EffectIntensity::Off);
    cfg.dof.max_blur_px = kDefaultDofMaxBlurPx * EffectIntensityScale(cfg.depth_of_field_tier);

    cfg.tonemap.mode = MapSettingsTonemapMode(video.tonemap_mode);
    cfg.cas.enabled = (video.cas_sharpness > 0);
    cfg.cas.sharpness = static_cast<f32>(video.cas_sharpness) * kPercentToScale;

    cfg.radiance_cascades = IntToLightingQuality(video.radiance_cascades);
    cfg.soft_shadows = IntToLightingQuality(video.soft_shadows);
    cfg.ambient_occlusion = IntToLightingQuality(video.ambient_occlusion);
    cfg.depth_fog = IntToEffectIntensity(video.depth_fog);
    cfg.rim_lighting = IntToEffectIntensity(video.rim_lighting);
    cfg.surface_sheen = IntToEffectIntensity(video.surface_sheen);
    cfg.water_effects = IntToEffectIntensity(video.water_effects);
    cfg.scene_detail = IntToEffectIntensity(video.scene_detail);
    cfg.contact_shadows = IntToEffectIntensity(video.contact_shadows);
    cfg.pbr_shading = IntToEffectIntensity(video.pbr_shading);
    cfg.pbr_micro_relief = IntToEffectIntensity(video.pbr_micro_relief);
    cfg.status_aura_fx = IntToEffectIntensity(video.status_aura_fx);

    cfg.diorama_details = video.diorama_details;
    cfg.reduced_motion = video.reduced_motion;
    cfg.modern_lighting = video.modern_lighting;
    cfg.modern_shadows = video.modern_shadows;
    cfg.hide_painted_shadows = video.hide_painted_shadows;
    cfg.radiance_all_lighting = video.radiance_all_lighting;
    cfg.precise_geometry = video.precise_geometry;
    cfg.fxaa = video.FxaaEnabled();

    cfg.color_grade = static_cast<u8>(std::clamp(video.color_grade, 0, settings::kMaxColorGradeMode));
    cfg.hdr_mode = static_cast<u8>(std::clamp(video.hdr_mode, 0, static_cast<core::i32>(settings::HdrMode::On)));
    cfg.hdr_peak_nits = static_cast<f32>(video.hdr_peak_nits);
    cfg.hdr_paper_white_nits = static_cast<f32>(video.hdr_paper_white_nits);
    cfg.base_light_scale = static_cast<f32>(video.base_light) * kPercentToScale;
    cfg.light_intensity_scale = static_cast<f32>(video.light_intensity) * kPercentToScale;
    cfg.light_reach_scale = static_cast<f32>(video.light_reach) * kPercentToScale;
    cfg.shadow_strength_scale = static_cast<f32>(video.shadow_strength) * kPercentToScale;
    cfg.occlusion_reveal = static_cast<u8>(std::clamp(video.occlusion_reveal, 0, settings::kMaxOcclusionReveal));
    cfg.occlusion_reveal_strength =
        static_cast<f32>(std::clamp(video.occlusion_reveal_strength, 0, settings::kMaxOcclusionRevealPct)) *
        kPercentToScale;
    cfg.occlusion_reveal_softness =
        static_cast<f32>(std::clamp(video.occlusion_reveal_softness, 0, settings::kMaxOcclusionRevealPct)) *
        kPercentToScale;

    return SanitizeHd2dPostConfig(cfg);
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

    out.color_grade = std::min(config.color_grade, kMaxColorGradeU8);
    out.hdr_mode = std::min(config.hdr_mode, kMaxHdrModeU8);
    out.hdr_peak_nits =
        ClampFinite(config.hdr_peak_nits, static_cast<f32>(settings::kMinHdrPeakNits),
                    static_cast<f32>(settings::kMaxHdrPeakNits), static_cast<f32>(settings::kDefaultHdrPeakNits));
    out.hdr_paper_white_nits = ClampFinite(
        config.hdr_paper_white_nits, static_cast<f32>(settings::kMinHdrPaperWhiteNits),
        static_cast<f32>(settings::kMaxHdrPaperWhiteNits), static_cast<f32>(settings::kDefaultHdrPaperWhiteNits));
    out.base_light_scale =
        ClampFinite(config.base_light_scale, kMinBaseLightScale, kMaxBaseLightScale, kDefaultBaseLightScale);
    out.light_intensity_scale = ClampFinite(config.light_intensity_scale, kMinLightIntensityScale,
                                            kMaxLightIntensityScale, kDefaultLightIntensityScale);
    out.light_reach_scale =
        ClampFinite(config.light_reach_scale, kMinLightReachScale, kMaxLightReachScale, kDefaultLightReachScale);
    out.shadow_strength_scale = ClampFinite(config.shadow_strength_scale, kMinShadowStrengthScale,
                                            kMaxShadowStrengthScale, kDefaultShadowStrengthScale);
    out.contact_shadows = ClampEffectIntensity(config.contact_shadows, EffectIntensity::Strong);
    out.pbr_shading = ClampEffectIntensity(config.pbr_shading, EffectIntensity::Strong);
    out.pbr_micro_relief = ClampEffectIntensity(config.pbr_micro_relief, EffectIntensity::Strong);
    out.status_aura_fx = ClampEffectIntensity(config.status_aura_fx, EffectIntensity::Strong);
    out.occlusion_reveal = std::min(config.occlusion_reveal, kMaxOcclusionRevealU8);
    constexpr f32 kDefaultOccStrength = 0.70f;
    constexpr f32 kDefaultOccSoftness = 0.50f;
    out.occlusion_reveal_strength = ClampFinite(config.occlusion_reveal_strength, 0.0f, kUnitMax, kDefaultOccStrength);
    out.occlusion_reveal_softness = ClampFinite(config.occlusion_reveal_softness, 0.0f, kUnitMax, kDefaultOccSoftness);
    return out;
}

OcclusionRevealParams ResolveOcclusionRevealParams(OcclusionRevealMode mode, i32 strength_pct,
                                                   i32 softness_pct) noexcept {
    constexpr f32 kWallSolid = 1.0f;
    constexpr f32 kBacklitBaseOpacity = 0.92f;
    constexpr f32 kBacklitOpacitySpan = 0.04f;
    constexpr f32 kDitherOpacity = 0.78f;
    constexpr f32 kCutawayOpacity = 0.62f;
    constexpr f32 kGlassOpacity = 0.84f;
    constexpr f32 kEchoOpacity = 0.88f;
    constexpr f32 kInkOpacity = 0.92f;
    constexpr f32 kContourOpacity = 0.94f;
    const f32 str = static_cast<f32>(std::clamp(strength_pct, 0, settings::kMaxOcclusionRevealPct)) * kPercentToScale;
    const f32 soft = static_cast<f32>(std::clamp(softness_pct, 0, settings::kMaxOcclusionRevealPct)) * kPercentToScale;
    if (mode == OcclusionRevealMode::Off) {
        return OcclusionRevealParams{mode, kWallSolid, 0.0f, soft};
    }
    f32 wall = kWallSolid;
    switch (mode) {
    case OcclusionRevealMode::Off:
        wall = kWallSolid;
        break;
    case OcclusionRevealMode::BacklitRim:
        wall = kBacklitBaseOpacity - str * kBacklitOpacitySpan;
        break;
    case OcclusionRevealMode::DitheredStipple:
        wall = kDitherOpacity;
        break;
    case OcclusionRevealMode::SoftCutaway:
        wall = kCutawayOpacity;
        break;
    case OcclusionRevealMode::FresnelGlass:
        wall = kGlassOpacity;
        break;
    case OcclusionRevealMode::CrystalEcho:
        wall = kEchoOpacity;
        break;
    case OcclusionRevealMode::InkSilhouette:
        wall = kInkOpacity;
        break;
    case OcclusionRevealMode::Contour:
        wall = kContourOpacity;
        break;
    }
    return OcclusionRevealParams{mode, wall, str, soft};
}

Hd2dPostConfig ResolveEffectivePostConfig(const Hd2dPostConfig& config, const rhi::DeviceCapabilities& caps) noexcept {
    Hd2dPostConfig out = SanitizeHd2dPostConfig(config);
    const rhi::FeatureTier tier = rhi::ClassifyFeatureTier(caps);
    if (!rhi::HasHdrTargetSupport(caps)) {
        out.bloom.enabled = false;
        out.bloom_tier = EffectIntensity::Off;
        out.tonemap.exposure_ev = 0.0f;
    }
    if (!caps.supports_depth_mrt) {
        out.dof.enabled = false;
        out.depth_of_field_tier = EffectIntensity::Off;
        out.depth_fog = EffectIntensity::Off;
        out.surface_sheen = EffectIntensity::Off;
        out.ambient_occlusion = LightingQuality::Off;
        out.contact_shadows = EffectIntensity::Off;
        out.pbr_micro_relief = EffectIntensity::Off;
        out.diorama_details = false;
    }
    if (tier == rhi::FeatureTier::Basic) {
        out.bloom.enabled = false;
        out.dof.enabled = false;
        out.vignette.enabled = false;
        out.diorama_details = false;
        out.modern_lighting = false;
        out.modern_shadows = false;
        out.radiance_all_lighting = false;
        SetAllEffects(out, LightingQuality::Off, EffectIntensity::Off);
        out.contact_shadows = EffectIntensity::Off;
        out.pbr_shading = EffectIntensity::Off;
        out.pbr_micro_relief = EffectIntensity::Off;
        out.status_aura_fx = EffectIntensity::Off;
    } else if (tier == rhi::FeatureTier::Standard) {
        out.bloom.mip_count = std::min(out.bloom.mip_count, kLowPowerBloomMips);
        ClampAllEffects(out, LightingQuality::High, EffectIntensity::Balanced);
    } else {
        ClampAllEffects(out, LightingQuality::Ultra, EffectIntensity::Strong);
    }
    if (out.reduced_motion) {
        out.dof.enabled = false;
        out.depth_of_field_tier = EffectIntensity::Off;
    }
    if (out.flash_reduction) {
        out.bloom.intensity = std::min(out.bloom.intensity, kDefaultBloomIntensity);
        out.tonemap.exposure_ev = std::min(out.tonemap.exposure_ev, 0.0f);
    }
    return out;
}

Hd2dPassPlan PlanHd2dPasses(const Hd2dPostConfig& config, u32 width_px, u32 height_px, u32 bloom_divisor) {
    Hd2dPassPlan plan{};
    plan.source_width_px = width_px;
    plan.source_height_px = height_px;
    if (width_px == 0u || height_px == 0u) return plan;

    const Hd2dPostConfig safe = SanitizeHd2dPostConfig(config);
    const u32 bloom_w = DownsampleDim(width_px, bloom_divisor);
    const u32 bloom_h = DownsampleDim(height_px, bloom_divisor);

    if (safe.bloom.enabled && safe.bloom.intensity > 0.0f) {
        plan.passes.push_back(Hd2dPassDesc{Hd2dPassKind::BloomExtract, "hd2d_bloom_extract", "post_bloom_extract",
                                           bloom_w, bloom_h, true, safe.bloom.threshold_ev, safe.bloom.intensity,
                                           safe.bloom.scatter, static_cast<f32>(safe.bloom.mip_count)});
        plan.passes.push_back(Hd2dPassDesc{Hd2dPassKind::BloomBlur, "hd2d_bloom_blur", "post_bloom_blur", bloom_w,
                                           bloom_h, true, safe.bloom.scatter, static_cast<f32>(safe.bloom.mip_count),
                                           0.0f, 0.0f});
    }

    if (safe.dof.enabled && safe.dof.max_blur_px > 0.0f) {
        plan.passes.push_back(Hd2dPassDesc{
            Hd2dPassKind::TiltShiftDof, "hd2d_tilt_shift_dof", "post_tilt_shift_dof", width_px, height_px, true,
            safe.dof.focus_center_y, safe.dof.focus_band_half_height, safe.dof.falloff_width, safe.dof.max_blur_px});
    }

    plan.passes.push_back(Hd2dPassDesc{Hd2dPassKind::Tonemap, "hd2d_tonemap", Hd2dTonemapModeName(safe.tonemap.mode),
                                       width_px, height_px, true, safe.tonemap.exposure_ev, safe.tonemap.contrast,
                                       safe.tonemap.saturation, static_cast<f32>(static_cast<u8>(safe.tonemap.mode))});

    if (safe.cas.enabled && safe.cas.sharpness > 0.0f) {
        plan.passes.push_back(Hd2dPassDesc{Hd2dPassKind::CasSharpen, "hd2d_cas_sharpen", "post_cas", width_px,
                                           height_px, false, safe.cas.sharpness, 0.0f, 0.0f, 0.0f});
    }

    if (safe.vignette.enabled && safe.vignette.intensity > 0.0f) {
        plan.passes.push_back(Hd2dPassDesc{Hd2dPassKind::Vignette, "hd2d_vignette", "post_vignette", width_px,
                                           height_px, false, safe.vignette.intensity, safe.vignette.roundness,
                                           safe.vignette.smoothness, 0.0f});
    }

    return plan;
}

Hd2dPassPlan PlanHd2dPasses(const Hd2dPostConfig& config, u32 width_px, u32 height_px,
                            const rhi::DeviceCapabilities& caps) {
    const Hd2dPostConfig effective = ResolveEffectivePostConfig(config, caps);
    return PlanHd2dPasses(effective, width_px, height_px, ResolveBloomDownsampleDivisor(caps));
}

} // namespace client
