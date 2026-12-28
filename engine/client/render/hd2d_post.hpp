#pragma once

// Typed HD-2D post-FX configuration and zero-allocation render pass planner
// (bloom, tilt-shift depth of field, tonemapping, CAS sharpen, vignette).

#include <engine/core/memory/small_vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/rhi/types.hpp>

namespace client {

using core::f32;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;

inline constexpr usize kMaxHd2dPasses = 8u;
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
    Agx,
    Aces,
};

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
    Hd2dTonemapMode mode = Hd2dTonemapMode::Agx;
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
};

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
    core::SmallVector<Hd2dPassDesc, kMaxHd2dPasses> passes;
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
[[nodiscard]] Hd2dPostConfig SanitizeHd2dPostConfig(const Hd2dPostConfig& config) noexcept;
[[nodiscard]] Hd2dPostConfig ResolveEffectivePostConfig(const Hd2dPostConfig& config,
                                                        const rhi::DeviceCapabilities& caps) noexcept;
[[nodiscard]] Hd2dPassPlan PlanHd2dPasses(const Hd2dPostConfig& config, u32 width_px, u32 height_px,
                                          u32 bloom_divisor = 2u) noexcept;
[[nodiscard]] Hd2dPassPlan PlanHd2dPasses(const Hd2dPostConfig& config, u32 width_px, u32 height_px,
                                          const rhi::DeviceCapabilities& caps) noexcept;

} // namespace client
