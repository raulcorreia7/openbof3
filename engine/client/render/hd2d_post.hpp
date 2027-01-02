#pragma once

// Typed HD-2D post-FX configuration and zero-allocation render pass planner
// (bloom, tilt-shift depth of field, tonemapping, CAS sharpen, vignette).

#include <engine/core/memory/small_vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/rhi/types.hpp>

namespace client {

namespace settings {
struct VideoSettings;
} // namespace settings

using core::f32;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;

inline constexpr usize kInlineHd2dPassCapacity = 16u;
inline constexpr u32 kDefaultBloomMipCount = 4u;
inline constexpr u32 kMaxBloomMipCount = 6u;
inline constexpr f32 kDefaultBloomThresholdEv = 1.0f;
inline constexpr f32 kDefaultBloomIntensity = 0.16f;
inline constexpr f32 kDefaultBloomScatter = 0.65f;
inline constexpr f32 kDefaultDofFocusCenterY = 0.50f;
inline constexpr f32 kDefaultDofBandHalfHeight = 0.20f;
inline constexpr f32 kDefaultDofFalloffWidth = 0.22f;
inline constexpr f32 kDefaultDofMaxBlurPx = 4.0f;
inline constexpr f32 kDefaultTonemapContrast = 1.0f;
inline constexpr f32 kDefaultTonemapSaturation = 1.0f;
inline constexpr f32 kDefaultCasSharpness = 0.35f;
inline constexpr f32 kDefaultVignetteIntensity = 0.12f;
inline constexpr f32 kDefaultVignetteRoundness = 0.85f;
inline constexpr f32 kDefaultVignetteSmoothness = 0.45f;

enum class Hd2dPresetId : u8 {
    ClassicCrisp = 0,
    Hd2dBalanced,
    Hd2dCinematic,
    HandheldLowPower,
    Diorama,
};

enum class Hd2dTonemapMode : u8 {
    Neutral = 0,
    Agx = 1,
    Aces = 2,
    None = 3,
    Reinhard = 4,
};

[[nodiscard]] constexpr u32 ResolveTonemapShaderOp(Hd2dTonemapMode mode) noexcept {
    switch (mode) {
    case Hd2dTonemapMode::None:
        return 0u;
    case Hd2dTonemapMode::Reinhard:
        return 1u;
    case Hd2dTonemapMode::Aces:
        return 2u;
    case Hd2dTonemapMode::Agx:
        return 3u;
    case Hd2dTonemapMode::Neutral:
        return 4u;
    }
    return 4u;
}

// Explicit ABI-to-GLSL map for EngineEnvironment::tonemap (ENGINE_TONEMAP_*):
//   0 = Original (fallback to post_mode)
//   1 = PBR Neutral -> GLSL op 4
//   2 = AgX         -> GLSL op 3
//   3 = ACES        -> GLSL op 2
[[nodiscard]] constexpr u32 ResolveEnvTonemapShaderOp(u8 env_tonemap, Hd2dTonemapMode post_mode) noexcept {
    constexpr u8 kAbiTonemapPbrNeutral = 1u;
    constexpr u8 kAbiTonemapAgx = 2u;
    constexpr u8 kAbiTonemapAces = 3u;
    switch (env_tonemap) {
    case kAbiTonemapPbrNeutral:
        return ResolveTonemapShaderOp(Hd2dTonemapMode::Neutral);
    case kAbiTonemapAgx:
        return ResolveTonemapShaderOp(Hd2dTonemapMode::Agx);
    case kAbiTonemapAces:
        return ResolveTonemapShaderOp(Hd2dTonemapMode::Aces);
    default:
        return ResolveTonemapShaderOp(post_mode);
    }
}

enum class LightingQuality : u8 {
    Off = 0,
    Low = 1,
    Medium = 2,
    High = 3,
    Ultra = 4,
};

enum class EffectIntensity : u8 {
    Off = 0,
    Subtle = 1,
    Balanced = 2,
    Strong = 3,
};

inline constexpr f32 kIntensitySubtleScale = 0.55f;
inline constexpr f32 kIntensityBalancedScale = 1.0f;
inline constexpr f32 kIntensityStrongScale = 1.45f;

[[nodiscard]] constexpr f32 EffectIntensityScale(EffectIntensity level) noexcept {
    switch (level) {
    case EffectIntensity::Off:
        return 0.0f;
    case EffectIntensity::Subtle:
        return kIntensitySubtleScale;
    case EffectIntensity::Balanced:
        return kIntensityBalancedScale;
    case EffectIntensity::Strong:
        return kIntensityStrongScale;
    }
    return 0.0f;
}

enum class Hd2dPassKind : u8 {
    BloomExtract = 0,
    BloomBlur,
    TiltShiftDof,
    Tonemap,
    CasSharpen,
    Vignette,
};

struct BloomConfig {
    bool enabled = true;
    f32 threshold_ev = kDefaultBloomThresholdEv;
    f32 intensity = kDefaultBloomIntensity;
    f32 scatter = kDefaultBloomScatter;
    u32 mip_count = kDefaultBloomMipCount;
};

struct TiltShiftDofConfig {
    bool enabled = true;
    f32 focus_center_y = kDefaultDofFocusCenterY;
    f32 focus_band_half_height = kDefaultDofBandHalfHeight;
    f32 falloff_width = kDefaultDofFalloffWidth;
    f32 max_blur_px = kDefaultDofMaxBlurPx;
};

struct TonemapConfig {
    Hd2dTonemapMode mode = Hd2dTonemapMode::Neutral;
    f32 exposure_ev = 0.0f;
    f32 contrast = kDefaultTonemapContrast;
    f32 saturation = kDefaultTonemapSaturation;
};

struct CasConfig {
    bool enabled = true;
    f32 sharpness = kDefaultCasSharpness;
};

struct VignetteConfig {
    bool enabled = true;
    f32 intensity = kDefaultVignetteIntensity;
    f32 roundness = kDefaultVignetteRoundness;
    f32 smoothness = kDefaultVignetteSmoothness;
};

struct Hd2dPostConfig {
    BloomConfig bloom{};
    TiltShiftDofConfig dof{};
    TonemapConfig tonemap{};
    CasConfig cas{};
    VignetteConfig vignette{};
    LightingQuality radiance_cascades = LightingQuality::Medium;
    LightingQuality soft_shadows = LightingQuality::Medium;
    LightingQuality ambient_occlusion = LightingQuality::Medium;
    EffectIntensity bloom_tier = EffectIntensity::Balanced;
    EffectIntensity depth_of_field_tier = EffectIntensity::Balanced;
    EffectIntensity depth_fog = EffectIntensity::Balanced;
    EffectIntensity rim_lighting = EffectIntensity::Balanced;
    EffectIntensity light_shafts = EffectIntensity::Balanced;
    EffectIntensity surface_sheen = EffectIntensity::Balanced;
    EffectIntensity water_effects = EffectIntensity::Balanced;
    EffectIntensity scene_detail = EffectIntensity::Balanced;
    bool diorama_details = false;
    bool reduced_motion = false;
    bool flash_reduction = false;
    bool modern_lighting = false;
    bool modern_shadows = false;
    bool hide_painted_shadows = false;
    bool radiance_all_lighting = false;
    bool precise_geometry = true;
    bool fxaa = false;
    u8 color_grade = 0u;
    u8 hdr_mode = 0u;
    f32 hdr_peak_nits = 1000.0f;
    f32 hdr_paper_white_nits = 200.0f;
    f32 base_light_scale = 1.0f;
    f32 light_intensity_scale = 0.65f;
    f32 light_reach_scale = 0.80f;
    f32 shadow_strength_scale = 0.55f;
    EffectIntensity contact_shadows = EffectIntensity::Off;
    EffectIntensity pbr_shading = EffectIntensity::Off;
    EffectIntensity pbr_micro_relief = EffectIntensity::Off;
    EffectIntensity status_aura_fx = EffectIntensity::Off;
    u8 occlusion_reveal = 0u;
    f32 occlusion_reveal_strength = 0.70f;
    f32 occlusion_reveal_softness = 0.50f;

    [[nodiscard]] constexpr bool HasShadowEffects() const noexcept {
        return modern_shadows || soft_shadows != LightingQuality::Off || ambient_occlusion != LightingQuality::Off ||
               contact_shadows != EffectIntensity::Off;
    }
};

enum class OcclusionRevealMode : u8 {
    Off = 0u,
    BacklitRim = 1u,
    DitheredStipple = 2u,
    SoftCutaway = 3u,
    FresnelGlass = 4u,
    CrystalEcho = 5u,
    InkSilhouette = 6u,
    Contour = 7u,
};

struct OcclusionRevealParams {
    OcclusionRevealMode mode = OcclusionRevealMode::BacklitRim;
    f32 wall_opacity = 0.90f;
    f32 rim_intensity = 0.70f;
    f32 edge_softness = 0.50f;
};

[[nodiscard]] OcclusionRevealParams ResolveOcclusionRevealParams(OcclusionRevealMode mode, i32 strength_pct,
                                                                 i32 softness_pct) noexcept;

struct Hd2dPassDesc {
    Hd2dPassKind kind = Hd2dPassKind::Tonemap;
    StrView name;
    StrView shader_key;
    u32 target_width_px = 0u;
    u32 target_height_px = 0u;
    bool requires_linear_hdr = false;
    f32 param0 = 0.0f;
    f32 param1 = 0.0f;
    f32 param2 = 0.0f;
    f32 param3 = 0.0f;
};

struct Hd2dPassPlan {
    core::SmallVector<Hd2dPassDesc, kInlineHd2dPassCapacity> passes;
    u32 source_width_px = 0u;
    u32 source_height_px = 0u;
};

[[nodiscard]] constexpr u32 ResolveBloomDownsampleDivisor(const rhi::DeviceCapabilities& caps) noexcept {
    constexpr u32 kHalfResDivisor = 2u;
    constexpr u32 kQuarterResDivisor = 4u;
    return (caps.is_handheld_apu || caps.is_low_power_igpu) ? kQuarterResDivisor : kHalfResDivisor;
}

[[nodiscard]] StrView Hd2dPresetName(Hd2dPresetId id) noexcept;
[[nodiscard]] StrView Hd2dTonemapModeName(Hd2dTonemapMode mode) noexcept;
[[nodiscard]] Hd2dPostConfig MakeHd2dPostPreset(Hd2dPresetId id) noexcept;
[[nodiscard]] Hd2dPostConfig BuildHd2dPostConfigFromSettings(const settings::VideoSettings& video) noexcept;
[[nodiscard]] Hd2dPostConfig SanitizeHd2dPostConfig(const Hd2dPostConfig& config) noexcept;
[[nodiscard]] Hd2dPostConfig ResolveEffectivePostConfig(const Hd2dPostConfig& config,
                                                        const rhi::DeviceCapabilities& caps) noexcept;
[[nodiscard]] Hd2dPassPlan PlanHd2dPasses(const Hd2dPostConfig& config, u32 width_px, u32 height_px,
                                          u32 bloom_divisor = 2u);
[[nodiscard]] Hd2dPassPlan PlanHd2dPasses(const Hd2dPostConfig& config, u32 width_px, u32 height_px,
                                          const rhi::DeviceCapabilities& caps);

} // namespace client
