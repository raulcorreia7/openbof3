#include <engine/client/render/shader_contracts.hpp>
#include <engine/client/render/world_lighting.hpp>
#include <engine/core/math/color.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

namespace client {
namespace {

constexpr f32 kDefaultEmissiveGain = 1.15f;
constexpr f32 kEpsilon = 1e-4f;
constexpr f32 kMaxWeatherIntensity = 2.0f;
constexpr f32 kMaxFogDensity = 0.55f;
constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr f32 kHoursPerDay = 24.0f;
constexpr f32 kSolarNoonHour = 12.0f;
constexpr f32 kSolarRiseHour = 6.0f;
constexpr f32 kSolarAzScale = 0.82f;
constexpr f32 kSolarDepthZ = 0.38f;
constexpr f32 kVerticalSunTolerance = 0.05f;

constexpr f32 kGiLow = 0.35f;
constexpr f32 kGiMedium = 0.60f;
constexpr f32 kGiHigh = 0.85f;
constexpr f32 kGiUltra = 1.0f;

constexpr f32 kShadowLow = 0.45f;
constexpr f32 kShadowMedium = 0.65f;
constexpr f32 kShadowHigh = 0.85f;
constexpr f32 kShadowUltra = 1.0f;

constexpr f32 kAoLow = 0.35f;
constexpr f32 kAoMedium = 0.55f;
constexpr f32 kAoHigh = 0.75f;
constexpr f32 kAoUltra = 0.95f;

constexpr f32 kWaterWetRippleBoost = 0.65f;
constexpr f32 kPbrDioramaBonus = 0.25f;
constexpr f32 kPbrMaxStrength = 1.5f;

constexpr f32 kLumaR = 0.2126f;
constexpr f32 kLumaG = 0.7152f;
constexpr f32 kLumaB = 0.0722f;

constexpr Vec3 kInteriorSkyScale{0.45f, 0.45f, 0.45f};
constexpr Vec3 kInteriorGroundScale{0.30f, 0.26f, 0.22f};
constexpr Vec3 kDefaultSunDir{0.35f, 0.85f, 0.40f};
constexpr Vec2 kDefaultSunCastDir{0.7f, 0.35f};

constexpr f32 kShadowIsoYScale = 0.52f;
constexpr f32 kShadowMinSunElev = 0.25f;
constexpr f32 kShadowBaseLenScale = 0.95f;
constexpr f32 kShadowMinLenFactor = 0.55f;
constexpr f32 kShadowMaxLenFactor = 2.6f;
constexpr f32 kShadowMinRadiusFactor = 0.65f;
constexpr f32 kShadowHeightScale = 0.55f;
constexpr f32 kShadowOvercastAtten = 0.65f;
constexpr f32 kShadowLocalReachMult = 2.5f;
constexpr f32 kShadowLocalBoost = 1.65f;
constexpr f32 kShadowMinSunLuma = 0.15f;
constexpr f32 kShadowMinLocalLuma = 0.25f;
constexpr f32 kShadowMinAmbientLuma = 0.15f;
constexpr f32 kShadowContactFallbackScale = 0.75f;
constexpr f32 kShadowSecondaryDotThreshold = -0.20f;
constexpr f32 kShadowSecondaryRampLo = 0.15f;
constexpr f32 kShadowSecondaryRampHi = 0.40f;
constexpr f32 kShadowSecondaryMinOpacity = 0.02f;
constexpr f32 kShadowOverheadRadiusUv = 0.045f;
constexpr f32 kShadowOverheadLenSuppress = 0.85f;
constexpr f32 kShadowOverheadContactBoost = 0.30f;
constexpr f32 kDiffuseGiBounceScale = 0.70f;
constexpr f32 kShadowMaxCastOpacity = 0.44f;
constexpr f32 kShadowMaxContactOpacity = 0.38f;
constexpr f32 kShadowOutdoorSkyFillBase = 0.14f;
constexpr f32 kShadowOutdoorSkyFillGain = 0.55f;
constexpr f32 kShadowOutdoorCastScale = 0.84f;
constexpr f32 kShadowSecondaryOpacityScale = 0.55f;
constexpr f32 kShadowSecondaryLenScale = 0.80f;
constexpr f32 kShadowGlazeSkyWeight = 0.22f;
constexpr f32 kShadowGlazeGroundWeight = 0.12f;
constexpr f32 kShadowGlazeMinRG = 0.02f;
constexpr f32 kShadowGlazeMaxRG = 0.22f;
constexpr f32 kShadowGlazeMinB = 0.04f;
constexpr f32 kShadowGlazeMaxB = 0.28f;
constexpr f32 kShadowOutdoorGlazeSkyWeight = 0.38f;
constexpr f32 kShadowOutdoorGlazeGroundWeight = 0.10f;
constexpr f32 kShadowOutdoorGlazeMaxRG = 0.26f;
constexpr f32 kShadowOutdoorGlazeMaxB = 0.36f;

constexpr f32 kLightEdgeMarginUv = 0.15f;
constexpr f32 kLightEdgeRadScale = 1.25f;
constexpr f32 kLightCenterWeightScale = 0.5f;
constexpr f32 kLightMinScoreLuma = 0.05f;
constexpr f32 kLightFlickerFreqA = 6.3f;
constexpr f32 kLightFlickerFreqB = 13.7f;
constexpr f32 kLightFlickerPhaseStep = 2.399963f;
constexpr f32 kLightFlickerPhaseMul = 1.7f;
constexpr f32 kLightFlickerAmpA = 0.028f;
constexpr f32 kLightFlickerAmpB = 0.016f;
constexpr f32 kLightFlickerWarmR = 1.0f;
constexpr f32 kLightFlickerWarmG = 0.55f;
constexpr f32 kLightFlickerWarmB = -0.30f;
constexpr f32 kLightCapFadeMult = 1.5f;
constexpr f32 kAccentChromaFocusLo = 0.65f;
constexpr f32 kAccentChromaFocusHi = 0.95f;
constexpr f32 kAccentChromaRadiusTighten = 0.18f;

constexpr f32 kShadowEdgeEntryMarginPx = 36.0f;
constexpr f32 kShadowEdgeEntryTauSec = 0.12f;
constexpr f32 kShadowSecondaryFadeCutoff = 0.005f;

constexpr f32 kCoreAspect4x3 = 4.0f / 3.0f;
constexpr f32 kWidescreenAspectEps = 0.02f;
constexpr f32 kWingCoreEdgeNdc = 1.02f;
constexpr f32 kWingDeepEdgeNdc = 1.18f;
constexpr f32 kWingVeilMaxAlpha = 0.18f;
constexpr f32 kWingOuterFadeStartNdc = 0.94f;
constexpr f32 kWingOuterFadeEndNdc = 1.02f;
constexpr f32 kWingVeilRgbFloor = 0.35f;

struct WeatherPaletteEntry {
    f32 wetness_scale = 0.0f;
    f32 overcast_scale = 0.0f;
    f32 fog_density = 0.0f;
    Vec3 fog_color{};
    Vec3 sky_zenith{};
    Vec3 ground_bounce{};
    bool scale_fog_by_intensity = false;
};

constexpr std::array<WeatherPaletteEntry, kWeatherPresetCount> kWeatherPalettes{{
    // Clear (zero haze cast, near-neutral sky/ground bounce preserving authentic palette)
    {0.0f, 0.0f, 0.0f, {0.26f, 0.26f, 0.27f}, {0.30f, 0.31f, 0.32f}, {0.22f, 0.22f, 0.21f}, false},
    // Rain
    {0.68f, 0.48f, 0.16f, {0.18f, 0.23f, 0.31f}, {0.20f, 0.25f, 0.34f}, {0.12f, 0.14f, 0.17f}, true},
    // Storm
    {0.92f, 0.74f, 0.26f, {0.11f, 0.14f, 0.22f}, {0.14f, 0.18f, 0.28f}, {0.09f, 0.10f, 0.14f}, true},
    // Snow
    {0.24f, 0.38f, 0.18f, {0.44f, 0.50f, 0.60f}, {0.34f, 0.40f, 0.52f}, {0.32f, 0.35f, 0.42f}, true},
    // Blizzard
    {0.24f, 0.66f, 0.30f, {0.50f, 0.56f, 0.66f}, {0.36f, 0.42f, 0.52f}, {0.35f, 0.38f, 0.45f}, true},
    // Dust
    {0.0f, 0.28f, 0.15f, {0.42f, 0.33f, 0.22f}, {0.36f, 0.30f, 0.22f}, {0.28f, 0.22f, 0.15f}, true},
    // Fireflies
    {0.0f, 0.0f, 0.0f, {0.26f, 0.26f, 0.27f}, {0.30f, 0.31f, 0.32f}, {0.22f, 0.22f, 0.21f}, false},
    // Embers
    {0.0f, 0.0f, 0.15f, {0.26f, 0.14f, 0.09f}, {0.34f, 0.20f, 0.12f}, {0.26f, 0.14f, 0.08f}, true},
    // Sandstorm
    {0.0f, 0.52f, 0.28f, {0.48f, 0.35f, 0.20f}, {0.40f, 0.31f, 0.20f}, {0.32f, 0.24f, 0.14f}, true},
    // Crystal
    {0.0f, 0.0f, 0.0f, {0.26f, 0.26f, 0.27f}, {0.30f, 0.31f, 0.32f}, {0.22f, 0.22f, 0.21f}, false},
    // Leaves
    {0.0f, 0.0f, 0.0f, {0.26f, 0.26f, 0.27f}, {0.30f, 0.31f, 0.32f}, {0.22f, 0.22f, 0.21f}, false},
}};

[[nodiscard]] constexpr f32 ResolveGiStrength(LightingQuality q) noexcept {
    switch (q) {
    case LightingQuality::Off:
        return 0.0f;
    case LightingQuality::Low:
        return kGiLow;
    case LightingQuality::Medium:
        return kGiMedium;
    case LightingQuality::High:
        return kGiHigh;
    case LightingQuality::Ultra:
        return kGiUltra;
    }
    return 0.0f;
}

[[nodiscard]] constexpr f32 ResolveShadowStrength(LightingQuality q) noexcept {
    switch (q) {
    case LightingQuality::Off:
        return 0.0f;
    case LightingQuality::Low:
        return kShadowLow;
    case LightingQuality::Medium:
        return kShadowMedium;
    case LightingQuality::High:
        return kShadowHigh;
    case LightingQuality::Ultra:
        return kShadowUltra;
    }
    return 0.0f;
}

[[nodiscard]] constexpr f32 ResolveAoStrength(LightingQuality q) noexcept {
    switch (q) {
    case LightingQuality::Off:
        return 0.0f;
    case LightingQuality::Low:
        return kAoLow;
    case LightingQuality::Medium:
        return kAoMedium;
    case LightingQuality::High:
        return kAoHigh;
    case LightingQuality::Ultra:
        return kAoUltra;
    }
    return 0.0f;
}

[[nodiscard]] constexpr WeatherPreset ClampWeatherPreset(u8 raw) noexcept {
    if (raw >= static_cast<u8>(kWeatherPresetCount)) return WeatherPreset::Clear;
    return static_cast<WeatherPreset>(raw);
}

[[nodiscard]] f32 Luma(Vec3 rgb) noexcept {
    return std::max(0.0f, rgb.x * kLumaR + rgb.y * kLumaG + rgb.z * kLumaB);
}

template <class V> [[nodiscard]] V SafeNormalizeOr(V v, V fallback) noexcept {
    return core::math::SafeNormalize(v, fallback, kEpsilon * kEpsilon);
}

[[nodiscard]] Vec3 ResolveSunDirection(const sim::SceneEnvironment& env) noexcept {
    const Vec3 raw = env.sun_direction;
    const bool is_default_vertical = std::abs(raw.x) < kEpsilon && std::abs(raw.z) < kEpsilon &&
                                     std::abs(std::abs(raw.y) - 1.0f) < kVerticalSunTolerance;
    if (is_default_vertical && env.time_of_day > 0.0f && std::isfinite(env.time_of_day)) {
        const f32 hour = std::fmod(env.time_of_day, kHoursPerDay);
        const f32 phase = ((hour - kSolarRiseHour) / kSolarNoonHour) * kPi;
        const f32 elev = std::max(kShadowMinSunElev, std::abs(std::sin(phase)));
        const f32 az = std::cos(phase);
        return SafeNormalizeOr(Vec3{az * kSolarAzScale, elev, kSolarDepthZ}, kDefaultSunDir);
    }
    const Vec3 toward_sun = raw.y < -kEpsilon ? Vec3{-raw.x, -raw.y, -raw.z} : raw;
    return SafeNormalizeOr(toward_sun, kDefaultSunDir);
}

constexpr f32 kSmoothstepCoeffA = 3.0f;

[[nodiscard]] f32 Smoothstep(f32 edge0, f32 edge1, f32 x) noexcept {
    const f32 span = edge1 - edge0;
    if (std::abs(span) < kEpsilon) return x >= edge1 ? 1.0f : 0.0f;
    const f32 t = std::clamp((x - edge0) / span, 0.0f, 1.0f);
    return t * t * (kSmoothstepCoeffA - 2.0f * t);
}

[[nodiscard]] Vec2 BlendDirShortestArc(Vec2 from, Vec2 to, f32 alpha) noexcept {
    const Vec2 a = SafeNormalizeOr(from, kDefaultSunCastDir);
    const Vec2 b = SafeNormalizeOr(to, a);
    const f32 dot_v = std::clamp(a.x * b.x + a.y * b.y, -1.0f, 1.0f);
    const f32 cross_v = a.x * b.y - a.y * b.x;
    const f32 delta = std::atan2(cross_v, dot_v) * std::clamp(alpha, 0.0f, 1.0f);
    const f32 c = std::cos(delta);
    const f32 s = std::sin(delta);
    return SafeNormalizeOr(Vec2{a.x * c - a.y * s, a.x * s + a.y * c}, b);
}

struct LightCandidate {
    UnifiedLocalLight light{};
    f32 score = 0.0f;
};

[[nodiscard]] Vec3 ApplyWarmMicroFlicker(Vec3 linear_color, u32 seed_id, f32 anim_time_sec,
                                         bool allow_flicker) noexcept {
    if (!allow_flicker) return linear_color;
    const f32 phase = static_cast<f32>(seed_id) * kLightFlickerPhaseStep;
    const f32 wave = std::sin(anim_time_sec * kLightFlickerFreqA + phase) * kLightFlickerAmpA +
                     std::sin(anim_time_sec * kLightFlickerFreqB + phase * kLightFlickerPhaseMul) * kLightFlickerAmpB;
    return Vec3{
        std::max(0.0f, linear_color.x * (1.0f + wave * kLightFlickerWarmR)),
        std::max(0.0f, linear_color.y * (1.0f + wave * kLightFlickerWarmG)),
        std::max(0.0f, linear_color.z * (1.0f + wave * kLightFlickerWarmB)),
    };
}

[[nodiscard]] bool BuildLightCandidate(Vec3 screen_pos, f32 screen_radius, Vec3 linear_color, f32 intensity,
                                       u32 seed_id, f32 anim_time_sec, bool allow_flicker, LightPriorityTier priority,
                                       bool casts_shadow, LightCandidate& out) noexcept {
    if (screen_radius <= kEpsilon || intensity <= 0.0f) return false;
    const f32 out_x = std::max(-screen_pos.x, screen_pos.x - 1.0f);
    const f32 out_y = std::max(-screen_pos.y, screen_pos.y - 1.0f);
    const f32 edge_dist = std::max({0.0f, out_x, out_y});
    const f32 edge_atten = 1.0f - Smoothstep(0.0f, screen_radius * kLightEdgeRadScale + kLightEdgeMarginUv, edge_dist);
    if (edge_atten <= kEpsilon) return false;

    const Vec2 center_delta{screen_pos.x - 0.5f, screen_pos.y - 0.5f};
    const f32 center_dist = std::sqrt(center_delta.x * center_delta.x + center_delta.y * center_delta.y);
    const f32 center_weight = 1.0f / (1.0f + center_dist * kLightCenterWeightScale);
    const f32 eff_intensity = intensity * edge_atten;

    const bool shadow_eligible = (priority == LightPriorityTier::PersistentWorld) || casts_shadow;
    f32 eff_radius = screen_radius;
    if (priority == LightPriorityTier::SecondaryAccent && !shadow_eligible) {
        const f32 peak = std::max({linear_color.x, linear_color.y, linear_color.z});
        const f32 min_c = std::min({linear_color.x, linear_color.y, linear_color.z});
        const f32 chroma_ratio = (peak - min_c) / std::max(peak, kEpsilon);
        const f32 chroma_focus = Smoothstep(kAccentChromaFocusLo, kAccentChromaFocusHi, chroma_ratio);
        eff_radius *= (1.0f - kAccentChromaRadiusTighten * chroma_focus);
    }

    out.light.screen_pos = screen_pos;
    out.light.screen_radius = eff_radius;
    out.light.linear_color = ApplyWarmMicroFlicker(linear_color, seed_id, anim_time_sec, allow_flicker);
    out.light.intensity = eff_intensity;
    out.light.priority = priority;
    out.light.casts_shadow = shadow_eligible;
    out.light.active = true;
    out.score = eff_intensity * std::max(kLightMinScoreLuma, Luma(out.light.linear_color)) * eff_radius * center_weight;
    return out.score > kEpsilon;
}

[[nodiscard]] bool CompareLightCandidates(const LightCandidate& a, const LightCandidate& b) noexcept {
    if (a.light.priority != b.light.priority) {
        return static_cast<core::u8>(a.light.priority) < static_cast<core::u8>(b.light.priority);
    }
    if (a.light.casts_shadow != b.light.casts_shadow) return a.light.casts_shadow;
    return a.score > b.score;
}

void SelectUnifiedLocalLights(const VisualFxSystem& fx, WeatherParticlePool& pool, bool allow_flicker,
                              WorldLightingState& out) noexcept {
    constexpr usize kMaxCandidates = kMaxLocalLightSlots + kMaxWeatherParticleLights;
    std::array<LightCandidate, kMaxCandidates> candidates{};
    usize cand_count = 0u;
    const f32 view_w = static_cast<f32>(out.viewport.x);
    const f32 inv_w = 1.0f / view_w;
    const f32 inv_h = 1.0f / static_cast<f32>(out.viewport.y);

    for (const LocalLightSlot& light : fx.LocalLights()) {
        if (!light.active || cand_count >= kMaxCandidates) continue;
        LightCandidate cand{};
        const Vec3 spos{light.position.x * inv_w, light.position.y * inv_h, light.position.z};
        const f32 srad = light.radius * out.light_reach_scale * inv_h;
        const f32 fade =
            light.duration_sec > kEpsilon ? std::clamp(light.remaining_sec / light.duration_sec, 0.0f, 1.0f) : 1.0f;
        if (BuildLightCandidate(spos, srad, light.linear_color, light.intensity * fade * out.light_intensity_scale,
                                light.source_id, out.anim_time_sec, allow_flicker, light.priority, light.casts_shadow,
                                cand)) {
            candidates[cand_count++] = cand;
        }
    }
    if (pool.HasActiveLights()) {
        std::array<ParticleLight, kMaxWeatherParticleLights> plights{};
        const usize pcount = pool.FillParticleLights(plights, view_w);
        for (usize i = 0u; i < pcount && cand_count < kMaxCandidates; ++i) {
            if (!plights[i].enabled) continue;
            const Vec3 srgb = UnpackRgb24(plights[i].color_rgb);
            const Vec3 lin{core::SrgbToLinear(srgb.x), core::SrgbToLinear(srgb.y), core::SrgbToLinear(srgb.z)};
            LightCandidate cand{};
            if (BuildLightCandidate({plights[i].x * inv_w, plights[i].y * inv_h, plights[i].view_z},
                                    plights[i].radius * out.light_reach_scale * inv_h, lin,
                                    plights[i].intensity * out.light_intensity_scale, plights[i].id, out.anim_time_sec,
                                    allow_flicker, LightPriorityTier::SecondaryAccent, false, cand)) {
                candidates[cand_count++] = cand;
            }
        }
    }
    if (cand_count == 0u) return;
    std::sort(candidates.begin(), candidates.begin() + static_cast<core::isize>(cand_count), CompareLightCandidates);
    const usize keep = std::min(cand_count, kMaxUnifiedLocalLights);
    const f32 cutoff_score = cand_count > kMaxUnifiedLocalLights ? candidates[kMaxUnifiedLocalLights].score : 0.0f;
    const LightPriorityTier cutoff_tier = cand_count > kMaxUnifiedLocalLights
                                              ? candidates[kMaxUnifiedLocalLights].light.priority
                                              : LightPriorityTier::SecondaryAccent;
    for (usize i = 0u; i < keep; ++i) {
        UnifiedLocalLight dst = candidates[i].light;
        if (cutoff_score > kEpsilon && dst.priority == cutoff_tier) {
            dst.intensity *= Smoothstep(cutoff_score, cutoff_score * kLightCapFadeMult, candidates[i].score);
        }
        out.local_lights[out.local_light_count++] = dst;
    }
}

[[nodiscard]] bool HasWorldRelighting(const sim::SceneEnvironment& env, const Hd2dPostConfig& post) noexcept {
    return env.hd_lighting || post.modern_lighting || post.diorama_details ||
           post.radiance_cascades != LightingQuality::Off || post.depth_fog != EffectIntensity::Off ||
           post.water_effects != EffectIntensity::Off || post.surface_sheen != EffectIntensity::Off ||
           post.pbr_shading != EffectIntensity::Off;
}

[[nodiscard]] bool HasAnyModernLighting(const sim::SceneEnvironment& env, const Hd2dPostConfig& post) noexcept {
    return HasWorldRelighting(env, post) || post.modern_shadows || post.soft_shadows != LightingQuality::Off ||
           post.ambient_occlusion != LightingQuality::Off || post.contact_shadows != EffectIntensity::Off;
}

} // namespace

WorldCameraAnchor BuildWorldCameraAnchor(Vec3 target, Vec3 right, Vec3 forward, f32 distance, f32 half_focal_x,
                                         f32 half_focal_y) noexcept {
    constexpr f32 kMinAnchorDist = 0.5f;
    constexpr f32 kMinHalfFocal = 0.1f;
    const f32 dist = std::isfinite(distance) ? std::max(kMinAnchorDist, distance) : kMinAnchorDist;
    const f32 hfx = std::isfinite(half_focal_x) ? std::max(kMinHalfFocal, half_focal_x) : 1.0f;
    const f32 hfy = std::isfinite(half_focal_y) ? std::max(kMinHalfFocal, half_focal_y) : 1.0f;
    const Vec2 r_dir = SafeNormalizeOr(Vec2{right.x, right.z}, Vec2{1.0f, 0.0f});
    const Vec2 f_dir = SafeNormalizeOr(Vec2{forward.x, forward.z}, Vec2{0.0f, -1.0f});
    return WorldCameraAnchor{
        .world_xz = Vec2{std::isfinite(target.x) ? target.x : 0.0f, std::isfinite(target.z) ? target.z : 0.0f},
        .world_span = Vec2{dist / hfx, dist / hfy},
        .right_xz = r_dir,
        .forward_xz = f_dir,
        .valid = true,
    };
}

Vec2 ReconstructWorldSurfaceXZ(Vec2 screen_uv, f32 depth, const WorldCameraAnchor& anchor) noexcept {
    constexpr f32 kFallbackSpan = 12.0f;
    constexpr f32 kDepthScaleNear = 0.78f;
    constexpr f32 kDepthScaleFar = 1.32f;
    constexpr f32 kDepthFocusPivot = 0.50f;
    if (!anchor.valid || anchor.world_span.x <= kEpsilon || anchor.world_span.y <= kEpsilon) {
        return Vec2{screen_uv.x * kFallbackSpan, screen_uv.y * kFallbackSpan};
    }
    const f32 depth_t = std::clamp((depth - kDepthFocusPivot) * 2.0f, 0.0f, 1.0f);
    const f32 depth_scale = kDepthScaleNear + (kDepthScaleFar - kDepthScaleNear) * depth_t;
    const Vec2 centered{screen_uv.x - 0.5f, screen_uv.y - 0.5f};
    return anchor.world_xz + anchor.right_xz * (centered.x * anchor.world_span.x * depth_scale) -
           anchor.forward_xz * (centered.y * anchor.world_span.y * depth_scale);
}

WeatherAtmosphere ResolveWeatherAtmosphere(const sim::SceneEnvironment& env, const Hd2dPostConfig& post) noexcept {
    WeatherAtmosphere out{};
    if (!HasAnyModernLighting(env, post)) return out;

    out.preset = ClampWeatherPreset(env.weather_kind);
    out.intensity =
        std::isfinite(env.weather_intensity) ? std::clamp(env.weather_intensity, 0.0f, kMaxWeatherIntensity) : 0.0f;
    const f32 w_norm = std::clamp(out.intensity, 0.0f, 1.0f);
    const f32 fog_tier = EffectIntensityScale(post.depth_fog);
    const f32 water_tier = EffectIntensityScale(post.water_effects);

    const WeatherPaletteEntry& pal =
        out.intensity > kEpsilon ? kWeatherPalettes[static_cast<usize>(out.preset)] : kWeatherPalettes[0u];
    out.wetness = env.interior ? 0.0f : std::clamp(w_norm * pal.wetness_scale, 0.0f, 1.0f);
    out.overcast = std::clamp(w_norm * pal.overcast_scale, 0.0f, 1.0f);

    f32 raw_fog_density = pal.scale_fog_by_intensity ? (pal.fog_density * w_norm) : pal.fog_density;
    if (env.interior && !pal.scale_fog_by_intensity) raw_fog_density = 0.0f;
    Vec3 sky = pal.sky_zenith;
    Vec3 ground = pal.ground_bounce;
    if (env.interior) {
        sky = Vec3{env.ambient_color.x * kInteriorSkyScale.x, env.ambient_color.y * kInteriorSkyScale.y,
                   env.ambient_color.z * kInteriorSkyScale.z};
        ground = Vec3{env.ambient_color.x * kInteriorGroundScale.x, env.ambient_color.y * kInteriorGroundScale.y,
                      env.ambient_color.z * kInteriorGroundScale.z};
    }

    out.fog_color = pal.fog_color;
    out.fog_density = std::clamp(raw_fog_density * fog_tier, 0.0f, kMaxFogDensity);
    out.water_ripple_strength = water_tier * (1.0f + out.wetness * kWaterWetRippleBoost);
    out.sky_zenith = sky;
    out.ground_bounce = ground;
    return out;
}

WorldLightingState BuildWorldLightingState(const sim::SceneEnvironment& env, const Hd2dPostConfig& post,
                                           const VisualFxSystem& fx, WeatherParticlePool& pool, UVec2 viewport,
                                           f32 anim_time_sec) noexcept {
    WorldLightingState out{};
    out.viewport = UVec2{std::max(1u, viewport.x), std::max(1u, viewport.y)};
    out.anim_time_sec = std::isfinite(anim_time_sec) ? anim_time_sec : 0.0f;
    out.weather = ResolveWeatherAtmosphere(env, post);
    out.sun_direction = ResolveSunDirection(env);
    out.sun_color =
        Vec3{std::max(0.0f, env.sun_color.x), std::max(0.0f, env.sun_color.y), std::max(0.0f, env.sun_color.z)};
    const f32 raw_sun_gain = std::max(0.0f, env.sun_color.w);
    out.sun_intensity = raw_sun_gain * (1.0f - out.weather.overcast * kShadowOvercastAtten);
    out.ambient_color = Vec3{std::max(0.0f, env.ambient_color.x), std::max(0.0f, env.ambient_color.y),
                             std::max(0.0f, env.ambient_color.z)};

    const bool relight = HasWorldRelighting(env, post);
    out.hd_mix = relight ? 1.0f : 0.0f;
    out.light_flags = 0u;
    if (post.diorama_details) {
        out.light_flags |= kLightFlagDetails;
        if (!env.interior) {
            // Scale golden daylight by the available sun so unlit scenes retain their authored palette.
            constexpr Vec3 kSunTint{1.08f, 1.01f, 0.85f};
            constexpr Vec3 kGroundTint{1.035f, 1.0f, 0.95f};
            const f32 daylight = std::clamp(out.sun_intensity, 0.0f, 1.0f);
            out.sun_color *= core::math::Lerp(Vec3{1.0f}, kSunTint, daylight);
            out.ambient_color *= core::math::Lerp(Vec3{1.0f}, kGroundTint, daylight);
        }
    }
    if (post.modern_shadows || post.soft_shadows != LightingQuality::Off) out.light_flags |= kLightFlagModernShadows;
    if (post.modern_lighting || env.hd_lighting || post.radiance_cascades != LightingQuality::Off) {
        out.light_flags |= kLightFlagModernLighting;
    }
    if (post.hide_painted_shadows) out.light_flags |= kLightFlagHidePaintedShadows;

    constexpr f32 kMinBaseLightScale = 0.25f;
    constexpr f32 kMaxBaseLightScale = 2.0f;
    constexpr f32 kMaxLightScale = 3.0f;
    constexpr f32 kMinReachScale = 0.10f;
    constexpr f32 kMaxShadowScale = 2.0f;
    out.base_light_scale = std::isfinite(post.base_light_scale)
                               ? std::clamp(post.base_light_scale, kMinBaseLightScale, kMaxBaseLightScale)
                               : 1.0f;
    out.light_intensity_scale =
        std::isfinite(post.light_intensity_scale) ? std::clamp(post.light_intensity_scale, 0.0f, kMaxLightScale) : 1.0f;
    out.light_reach_scale = std::isfinite(post.light_reach_scale)
                                ? std::clamp(post.light_reach_scale, kMinReachScale, kMaxLightScale)
                                : 1.0f;
    out.shadow_strength_scale = std::isfinite(post.shadow_strength_scale)
                                    ? std::clamp(post.shadow_strength_scale, 0.0f, kMaxShadowScale)
                                    : 1.0f;
    out.rc_quality = post.radiance_cascades;
    out.contact_strength = EffectIntensityScale(post.contact_shadows);

    out.gi_strength = ResolveGiStrength(post.radiance_cascades);
    const f32 pbr_base = std::max(EffectIntensityScale(post.surface_sheen), EffectIntensityScale(post.pbr_shading));
    out.pbr_strength = std::clamp(pbr_base + (post.diorama_details ? kPbrDioramaBonus : 0.0f), 0.0f, kPbrMaxStrength);
    if (post.soft_shadows != LightingQuality::Off) {
        out.shadow_strength = ResolveShadowStrength(post.soft_shadows);
    } else {
        out.shadow_strength = post.modern_shadows ? kShadowMedium : 0.0f;
    }
    out.ao_strength = ResolveAoStrength(post.ambient_occlusion);
    out.shadows_enabled =
        out.shadow_strength > 0.0f || out.ao_strength > 0.0f || out.contact_strength > 0.0f || post.modern_shadows;
    out.is_interior = env.interior;
    const auto occ_mode = static_cast<OcclusionRevealMode>(
        std::min<u8>(post.occlusion_reveal, static_cast<u8>(OcclusionRevealMode::Contour)));
    const i32 occ_str_pct = static_cast<i32>(std::lround(post.occlusion_reveal_strength * 100.0f));
    const i32 occ_soft_pct = static_cast<i32>(std::lround(post.occlusion_reveal_softness * 100.0f));
    out.occlusion_reveal = ResolveOcclusionRevealParams(occ_mode, occ_str_pct, occ_soft_pct);

    const bool allow_flicker = !post.reduced_motion && !post.flash_reduction;
    SelectUnifiedLocalLights(fx, pool, allow_flicker, out);

    return out;
}

Vec2 ProjectSunShadow(Vec3 sun_direction, const WorldCameraAnchor& camera) noexcept {
    if (!camera.valid) return {-sun_direction.x, sun_direction.z * kShadowIsoYScale};
    const Vec2 away{-sun_direction.x, -sun_direction.z};
    return {away.x * camera.right_xz.x + away.y * camera.right_xz.y,
            -(away.x * camera.forward_xz.x + away.y * camera.forward_xz.y) * kShadowIsoYScale};
}

CharacterShadowProjection SolveCharacterShadow(Vec2 foot_screen_px, f32 radius_px, f32 height_px,
                                               const WorldLightingState& lighting) noexcept {
    CharacterShadowProjection out{};
    if (!lighting.shadows_enabled || radius_px <= 0.0f) return out;

    const f32 view_w = static_cast<f32>(std::max(1u, lighting.viewport.x));
    const f32 view_h = static_cast<f32>(std::max(1u, lighting.viewport.y));
    const Vec2 foot_uv{foot_screen_px.x / view_w, foot_screen_px.y / view_h};
    const f32 aspect = view_w / view_h;

    const f32 sun_elev = std::clamp(lighting.sun_direction.y, kShadowMinSunElev, 1.0f);
    const Vec2 sun_cast_dir =
        SafeNormalizeOr(ProjectSunShadow(lighting.sun_direction, lighting.camera_anchor), kDefaultSunCastDir);
    const f32 sun_weight = lighting.sun_intensity * std::max(kShadowMinSunLuma, Luma(lighting.sun_color));

    Vec2 weighted_dir = sun_cast_dir * sun_weight;
    f32 total_direct = sun_weight;
    f32 overhead_accum = 0.0f;

    f32 strongest_opposing_weight = 0.0f;
    Vec2 strongest_opposing_dir{0.0f, 0.0f};
    for (u32 i = 0u; i < lighting.local_light_count && i < kMaxUnifiedLocalLights; ++i) {
        const UnifiedLocalLight& light = lighting.local_lights[i];
        const bool shadow_eligible = light.priority == LightPriorityTier::PersistentWorld || light.casts_shadow;
        if (!light.active || !shadow_eligible || light.screen_radius <= kEpsilon || light.intensity <= 0.0f) {
            continue;
        }
        const Vec2 delta_uv{(foot_uv.x - light.screen_pos.x) * aspect, foot_uv.y - light.screen_pos.y};
        const f32 dist = std::sqrt(delta_uv.x * delta_uv.x + delta_uv.y * delta_uv.y);
        const f32 reach = light.screen_radius * kShadowLocalReachMult;
        if (dist >= reach) continue;
        const f32 t = std::clamp(1.0f - (dist / reach), 0.0f, 1.0f);
        // C2 Hermite smoothstep falloff gives zero-slope entry/exit across light reach (zero pop-in).
        const f32 atten = t * t * (kSmoothstepCoeffA - 2.0f * t);
        const f32 local_weight =
            atten * light.intensity * std::max(kShadowMinLocalLuma, Luma(light.linear_color)) * kShadowLocalBoost;
        const f32 overhead_factor = Smoothstep(0.0f, kShadowOverheadRadiusUv, dist);
        const Vec2 away_dir = SafeNormalizeOr(Vec2{delta_uv.x, delta_uv.y * kShadowIsoYScale}, sun_cast_dir);
        weighted_dir += away_dir * (local_weight * overhead_factor);
        total_direct += local_weight;
        overhead_accum += local_weight * (1.0f - overhead_factor);

        const f32 alignment = away_dir.x * sun_cast_dir.x + away_dir.y * sun_cast_dir.y;
        const f32 dir_weight = local_weight * overhead_factor;
        if (alignment < kShadowSecondaryDotThreshold && dir_weight > strongest_opposing_weight) {
            strongest_opposing_weight = dir_weight;
            strongest_opposing_dir = away_dir;
        }
    }

    const f32 overhead_ratio = std::clamp(overhead_accum / std::max(kEpsilon, total_direct), 0.0f, 1.0f);
    out.cast_dir_2d = SafeNormalizeOr(weighted_dir, sun_cast_dir);
    const f32 eff_height = height_px > 0.0f ? height_px : radius_px * 2.0f;
    const f32 elev_stretch =
        std::clamp((1.0f / sun_elev) * kShadowBaseLenScale, kShadowMinLenFactor, kShadowMaxLenFactor);
    const f32 base_len = std::max(radius_px * kShadowMinRadiusFactor, eff_height * kShadowHeightScale * elev_stretch);
    out.cast_length_px = base_len * (1.0f - kShadowOverheadLenSuppress * overhead_ratio);

    const f32 outdoor_sky_fill =
        lighting.is_interior
            ? 0.0f
            : (kShadowOutdoorSkyFillBase + Luma(lighting.weather.sky_zenith) * kShadowOutdoorSkyFillGain);
    const f32 ambient_fill = std::max(kShadowMinAmbientLuma, Luma(lighting.ambient_color)) + outdoor_sky_fill +
                             lighting.gi_strength * kDiffuseGiBounceScale *
                                 Luma(lighting.weather.sky_zenith + lighting.weather.ground_bounce);
    const f32 contrast = total_direct / std::max(kEpsilon, total_direct + ambient_fill);
    const f32 overcast_atten = 1.0f - lighting.weather.overcast * kShadowOvercastAtten;

    const f32 shadow_scale = std::max(0.0f, lighting.shadow_strength_scale);
    const f32 outdoor_cast_scale = lighting.is_interior ? 1.0f : kShadowOutdoorCastScale;
    const f32 max_cast_opacity = kShadowMaxCastOpacity * outdoor_cast_scale;
    out.cast_opacity = std::clamp(
        lighting.shadow_strength * shadow_scale * contrast * overcast_atten * max_cast_opacity, 0.0f, max_cast_opacity);
    const f32 contact_driver = std::max(
        {lighting.ao_strength, lighting.contact_strength, lighting.shadow_strength * kShadowContactFallbackScale});
    const f32 contact_overhead_boost = 1.0f + kShadowOverheadContactBoost * overhead_ratio;
    out.contact_opacity = std::clamp(contact_driver * shadow_scale * kShadowMaxContactOpacity * contact_overhead_boost,
                                     0.0f, kShadowMaxContactOpacity);

    const f32 sky_w = lighting.is_interior ? kShadowGlazeSkyWeight : kShadowOutdoorGlazeSkyWeight;
    const f32 gnd_w = lighting.is_interior ? kShadowGlazeGroundWeight : kShadowOutdoorGlazeGroundWeight;
    const f32 max_rg = lighting.is_interior ? kShadowGlazeMaxRG : kShadowOutdoorGlazeMaxRG;
    const f32 max_b = lighting.is_interior ? kShadowGlazeMaxB : kShadowOutdoorGlazeMaxB;
    out.shadow_tint = Vec3{
        std::clamp(lighting.weather.sky_zenith.x * sky_w + lighting.weather.ground_bounce.x * gnd_w, kShadowGlazeMinRG,
                   max_rg),
        std::clamp(lighting.weather.sky_zenith.y * sky_w + lighting.weather.ground_bounce.y * gnd_w, kShadowGlazeMinRG,
                   max_rg),
        std::clamp(lighting.weather.sky_zenith.z * sky_w + lighting.weather.ground_bounce.z * gnd_w, kShadowGlazeMinB,
                   max_b),
    };

    const f32 opposing_ratio = strongest_opposing_weight / std::max(kEpsilon, total_direct);
    const f32 secondary_ramp = Smoothstep(kShadowSecondaryRampLo, kShadowSecondaryRampHi, opposing_ratio);
    if (secondary_ramp > kEpsilon && out.cast_opacity > kShadowSecondaryMinOpacity) {
        out.has_secondary = true;
        out.secondary_dir_2d = strongest_opposing_dir;
        out.secondary_length_px = out.cast_length_px * kShadowSecondaryLenScale;
        out.secondary_opacity = out.cast_opacity * kShadowSecondaryOpacityScale * secondary_ramp;
    }

    return out;
}

UnifiedSceneHdUniforms BuildUnifiedSceneHdUniforms(const WorldLightingState& lighting, bool brightmap_active) noexcept {
    const f32 inv_w = 1.0f / static_cast<f32>(std::max(1u, lighting.viewport.x));
    const f32 inv_h = 1.0f / static_cast<f32>(std::max(1u, lighting.viewport.y));
    const f32 aspect = static_cast<f32>(std::max(1u, lighting.viewport.x)) * inv_h;

    UnifiedSceneHdUniforms u{};
    u.ambient_hd = Vec4{lighting.ambient_color, lighting.hd_mix};
    u.sun_dir_gain = Vec4{lighting.sun_direction, lighting.sun_intensity};
    u.sun_emissive = Vec4{lighting.sun_color, brightmap_active ? kDefaultEmissiveGain : 0.0f};
    u.gi_sky_ground = Vec4{lighting.weather.sky_zenith, lighting.gi_strength};
    u.gi_bounce_pbr = Vec4{lighting.weather.ground_bounce, lighting.pbr_strength};
    u.weather_fog = Vec4{lighting.weather.fog_color, lighting.weather.fog_density};
    u.water_wet_time = Vec4{lighting.weather.wetness, lighting.weather.water_ripple_strength, lighting.anim_time_sec,
                            lighting.base_light_scale};
    u.viewport_inv = Vec4{inv_w, inv_h, aspect, 0.0f};
    for (usize i = 0u; i < kMaxUnifiedLocalLights; ++i) {
        const UnifiedLocalLight& l = lighting.local_lights[i];
        if (l.active) {
            u.local_pos_rad[i] = Vec4{l.screen_pos.x, l.screen_pos.y, l.screen_pos.z, l.screen_radius};
            u.local_col_int[i] = Vec4{l.linear_color, l.intensity};
        }
    }
    static_assert(sizeof(gfx::OcclusionRevealUbo) == sizeof(Vec4));
    const gfx::OcclusionRevealUbo occ_ubo{
        .mode = static_cast<f32>(static_cast<u8>(lighting.occlusion_reveal.mode)),
        .wall_opacity = lighting.occlusion_reveal.wall_opacity,
        .rim_intensity = lighting.occlusion_reveal.rim_intensity,
        .edge_softness = lighting.occlusion_reveal.edge_softness,
    };
    u.occlusion_reveal = Vec4{occ_ubo.mode, occ_ubo.wall_opacity, occ_ubo.rim_intensity, occ_ubo.edge_softness};
    u.material_meta = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    u.battle_occlusion = Vec4{0.0f, 0.0f, -1.0f, -1.0f};
    u.continuity_params = Vec4{lighting.continuity_ambient_scale, lighting.continuity_water_intensity,
                               lighting.continuity_grade_strength, lighting.continuity_shadow_opacity};
    return u;
}

gfx::ShadowCascadeHostUniforms BuildShadowCascadeHostUniforms(const ShadowCameraView& cam,
                                                              const WorldLightingState& lighting, u32 atlas_resolution,
                                                              bool enabled, bool use_poisson) noexcept {
    gfx::ShadowCascadeHostUniforms out{};
    const u32 safe_res = std::max(64u, atlas_resolution);
    const f32 inv_res = 1.0f / static_cast<f32>(safe_res);
    const Vec3 light_dir = SafeNormalizeOr(lighting.sun_direction, kDefaultSunDir);
    out.light_dir_and_count = {light_dir.x, light_dir.y, light_dir.z, 0.0f};
    out.shadow_params = {0.0f, inv_res, 0.5f, 0.0f};

    if (!enabled || !lighting.shadows_enabled || lighting.shadow_strength <= kEpsilon) {
        return out;
    }

    constexpr f32 kMaxShadowRange = 96.0f;
    constexpr f32 kSplitLambda = 0.65f;
    constexpr f32 kNormalOffsetBias = 0.35f;
    constexpr f32 kSlopeDepthBias = 0.0020f;
    constexpr f32 kConstantDepthBias = 0.0012f;
    constexpr f32 kPcfRadiusTexels = 1.50f;
    constexpr f32 kMaxCasterBackPull = 48.0f;
    constexpr f32 kMaxDepthPadding = 12.0f;

    const f32 near_z = std::max(0.01f, cam.near_plane);
    const f32 min_far_z = near_z + std::max(0.05f, near_z * 2.0f);
    const f32 far_z = std::clamp(cam.far_plane, min_far_z, kMaxShadowRange);
    const f32 scene_span = std::max(far_z - near_z, 0.05f);
    const f32 inv_fx = 1.0f / std::max(0.1f, cam.focal_x);
    const f32 inv_fy = 1.0f / std::max(0.1f, cam.focal_y);

    // Light view orthonormal basis: +Z points along light propagation (-light_dir) into scene.
    const Vec3 l_fwd = SafeNormalizeOr(Vec3{-light_dir.x, -light_dir.y, -light_dir.z}, Vec3{-0.35f, -0.85f, -0.40f});
    const Vec3 ref_up = std::abs(l_fwd.y) < 0.98f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 l_right = SafeNormalizeOr(core::math::Cross(ref_up, l_fwd), Vec3{1.0f, 0.0f, 0.0f});
    const Vec3 l_up = SafeNormalizeOr(core::math::Cross(l_fwd, l_right), Vec3{0.0f, 1.0f, 0.0f});

    const f32 tile_res = std::max(32.0f, static_cast<f32>(safe_res) * 0.5f);
    std::array<f32, gfx::kMaxShadowCascades + 1u> splits{};
    splits[0] = near_z;
    for (usize c = 1u; c <= gfx::kMaxShadowCascades; ++c) {
        const f32 frac = static_cast<f32>(c) / static_cast<f32>(gfx::kMaxShadowCascades);
        const f32 log_s = near_z * std::pow(far_z / near_z, frac);
        const f32 lin_s = near_z + (far_z - near_z) * frac;
        splits[c] = log_s * kSplitLambda + lin_s * (1.0f - kSplitLambda);
    }

    for (usize c = 0u; c < gfx::kMaxShadowCascades; ++c) {
        const f32 s_near = splits[c];
        const f32 s_far = splits[c + 1u];

        // Compute world-space frustum slice bounding sphere for rotation-invariant texel snapping.
        const std::array<f32, 2> z_slices{s_near, s_far};
        std::array<Vec3, 8> corners{};
        Vec3 center{0.0f, 0.0f, 0.0f};
        usize idx = 0u;
        for (const f32 z : z_slices) {
            const f32 hx = z * inv_fx;
            const f32 hy = z * inv_fy;
            const Vec3 zc = cam.eye + cam.forward * z;
            for (const f32 sx : {-1.0f, 1.0f}) {
                for (const f32 sy : {-1.0f, 1.0f}) {
                    const Vec3 pt = zc + cam.right * (sx * hx) + cam.up * (sy * hy);
                    corners[idx++] = pt;
                    center += pt;
                }
            }
        }
        center *= (1.0f / 8.0f);

        f32 radius = std::max(1e-3f, (s_far - s_near) * 0.25f);
        for (const Vec3& pt : corners) {
            const Vec3 d = pt - center;
            radius = std::max(radius, core::math::Length(d));
        }
        // Reserve the largest filter footprint plus a texel for gathering and snapping.
        constexpr f32 kFilterGutter = 9.0f;
        radius *= tile_res / (tile_res - 2.0f * kFilterGutter);
        const f32 quant_step = std::max(1e-4f, std::exp2(std::floor(std::log2(radius)) - 4.0f));
        radius = std::ceil(radius / quant_step) * quant_step;

        const f32 texel_world = (2.0f * radius) / tile_res;
        const f32 cx = core::math::Dot(center, l_right);
        const f32 cy = core::math::Dot(center, l_up);
        const f32 cz = core::math::Dot(center, l_fwd);
        const f32 snapped_x = std::floor(cx / texel_world + 0.5f) * texel_world;
        const f32 snapped_y = std::floor(cy / texel_world + 0.5f) * texel_world;

        const f32 back_pull = std::clamp(std::max(radius * 4.0f, scene_span * 1.5f), 0.25f, kMaxCasterBackPull);
        const f32 depth_pad = std::clamp(std::max(radius * 0.75f, scene_span * 0.25f), 0.05f, kMaxDepthPadding);
        const f32 z_min = cz - radius - back_pull;
        const f32 z_max = cz + radius + depth_pad;
        const f32 inv_r = 1.0f / std::max(radius, 1e-4f);
        const f32 inv_z = 1.0f / std::max(z_max - z_min, 1e-4f);

        // Row-major orthographic lightViewProj mapping worldPos -> Vulkan clip space (ndc.x/y in [-1,1], ndc.z in
        // [0,1]).
        gfx::ShadowCascadeParamUbo& dst = out.cascades[c];
        dst.light_view_proj[0] = {l_right.x * inv_r, l_right.y * inv_r, l_right.z * inv_r, -snapped_x * inv_r};
        dst.light_view_proj[1] = {l_up.x * inv_r, l_up.y * inv_r, l_up.z * inv_r, -snapped_y * inv_r};
        dst.light_view_proj[2] = {l_fwd.x * inv_z, l_fwd.y * inv_z, l_fwd.z * inv_z, -z_min * inv_z};
        dst.light_view_proj[3] = {0.0f, 0.0f, 0.0f, 1.0f};

        const f32 slice_span = std::max(s_far - s_near, 1e-3f);
        const f32 blend_margin = std::clamp(slice_span * 0.15f, 1e-3f, std::min(4.0f, slice_span * 0.35f));
        dst.split_depths_and_texel = {s_near, s_far, texel_world, blend_margin};
        dst.bias_and_pcf = {kNormalOffsetBias, kSlopeDepthBias, kConstantDepthBias,
                            kPcfRadiusTexels + 0.25f * static_cast<f32>(c)};
        const f32 tile_u = static_cast<f32>(c & 1u) * 0.5f;
        const f32 tile_v = static_cast<f32>(c >> 1u) * 0.5f;
        dst.atlas_rect = {tile_u, tile_v, 0.5f, 0.5f};
    }

    const u32 flags = gfx::kShadowFlagEnabled | gfx::kShadowFlagCascadeBlend | gfx::kShadowFlagAlphaCutout |
                      (use_poisson ? gfx::kShadowFlagPoissonPcf : 0u);
    out.light_dir_and_count = {light_dir.x, light_dir.y, light_dir.z, static_cast<f32>(gfx::kMaxShadowCascades)};
    out.shadow_params = {std::clamp(lighting.shadow_strength, 0.0f, 1.0f), inv_res, 0.5f, std::bit_cast<f32>(flags)};
    return out;
}

void ShadowTemporalSmoother::Reset() noexcept {
    m_entries = {};
    m_tick = 0u;
}

usize ShadowTemporalSmoother::ActiveCount() const noexcept {
    return static_cast<usize>(std::ranges::count_if(m_entries, &Entry::active));
}

CharacterShadowProjection ShadowTemporalSmoother::Smooth(u64 entity_id, Vec2 foot_screen_px,
                                                         const CharacterShadowProjection& target, f32 dt_sec,
                                                         f32 tau_sec, f32 cut_distance_px, UVec2 viewport) noexcept {
    ++m_tick;
    usize slot = kMaxSmoothedShadowEntities;
    usize lru_slot = 0u;
    u64 oldest_tick = m_entries[0].last_use_tick;
    for (usize i = 0u; i < kMaxSmoothedShadowEntities; ++i) {
        if (m_entries[i].active && m_entries[i].entity_id == entity_id) {
            slot = i;
            break;
        }
        if (!m_entries[i].active) {
            lru_slot = i;
            oldest_tick = 0u;
        } else if (oldest_tick != 0u && m_entries[i].last_use_tick < oldest_tick) {
            lru_slot = i;
            oldest_tick = m_entries[i].last_use_tick;
        }
    }

    const bool is_new = (slot == kMaxSmoothedShadowEntities);
    if (is_new) slot = lru_slot;
    Entry& entry = m_entries[slot];

    const Vec2 delta_px = foot_screen_px - entry.last_foot_px;
    const f32 move_sq = delta_px.x * delta_px.x + delta_px.y * delta_px.y;
    const bool is_cut = !is_new && (move_sq > cut_distance_px * cut_distance_px);
    if (dt_sec <= 0.0f || tau_sec <= 0.0f || is_cut) {
        entry = Entry{entity_id, foot_screen_px, target, m_tick, true};
        return target;
    }

    if (is_new) {
        bool near_edge = false;
        if (viewport.x > 0u && viewport.y > 0u) {
            const f32 vw = static_cast<f32>(viewport.x);
            const f32 vh = static_cast<f32>(viewport.y);
            const f32 edge_d =
                std::min({foot_screen_px.x, vw - foot_screen_px.x, foot_screen_px.y, vh - foot_screen_px.y});
            near_edge = edge_d < kShadowEdgeEntryMarginPx;
        }
        entry = Entry{entity_id, foot_screen_px, target, m_tick, true};
        if (!near_edge) return target;
        const f32 ramp = std::clamp(1.0f - std::exp(-dt_sec / kShadowEdgeEntryTauSec), 0.0f, 1.0f);
        entry.state.cast_opacity = target.cast_opacity * ramp;
        entry.state.contact_opacity = target.contact_opacity * ramp;
        entry.state.secondary_opacity = target.secondary_opacity * ramp;
        return entry.state;
    }

    const f32 alpha = std::clamp(1.0f - std::exp(-dt_sec / tau_sec), 0.0f, 1.0f);
    CharacterShadowProjection next = entry.state;
    next.cast_dir_2d = BlendDirShortestArc(entry.state.cast_dir_2d, target.cast_dir_2d, alpha);
    next.cast_length_px += (target.cast_length_px - entry.state.cast_length_px) * alpha;
    next.cast_opacity += (target.cast_opacity - entry.state.cast_opacity) * alpha;
    next.contact_opacity += (target.contact_opacity - entry.state.contact_opacity) * alpha;
    next.shadow_tint += (target.shadow_tint - entry.state.shadow_tint) * alpha;

    if (target.has_secondary) {
        next.secondary_dir_2d = entry.state.has_secondary
                                    ? BlendDirShortestArc(entry.state.secondary_dir_2d, target.secondary_dir_2d, alpha)
                                    : target.secondary_dir_2d;
        next.secondary_length_px = entry.state.has_secondary
                                       ? (entry.state.secondary_length_px +
                                          (target.secondary_length_px - entry.state.secondary_length_px) * alpha)
                                       : target.secondary_length_px;
        const f32 prev_op = entry.state.has_secondary ? entry.state.secondary_opacity : 0.0f;
        next.secondary_opacity = prev_op + (target.secondary_opacity - prev_op) * alpha;
        next.has_secondary = next.secondary_opacity > kShadowSecondaryFadeCutoff;
    } else if (entry.state.has_secondary) {
        next.secondary_opacity = entry.state.secondary_opacity * (1.0f - alpha);
        next.has_secondary = next.secondary_opacity > kShadowSecondaryFadeCutoff;
    }

    entry.last_foot_px = foot_screen_px;
    entry.state = next;
    entry.last_use_tick = m_tick;
    return next;
}

f32 ComputeWidescreenWingAlpha(f32 ndc_x, f32 viewport_aspect, bool staged_wing_actor, bool already_revealed,
                               f32 /*dt_sec*/) noexcept {
    if (viewport_aspect <= kCoreAspect4x3 + kWidescreenAspectEps) return 1.0f;
    const f32 abs_ndc = std::abs(ndc_x);
    if (!staged_wing_actor) {
        return Smoothstep(kWingOuterFadeEndNdc, kWingOuterFadeStartNdc, abs_ndc);
    }
    const f32 abs_core_x = abs_ndc * (viewport_aspect / kCoreAspect4x3);
    if (already_revealed || abs_core_x <= kWingCoreEdgeNdc) return 1.0f;
    if (abs_core_x >= kWingDeepEdgeNdc) return 0.0f;
    return kWingVeilMaxAlpha * Smoothstep(kWingDeepEdgeNdc, kWingCoreEdgeNdc, abs_core_x);
}

void WidescreenWingRevealTracker::ResetForSceneCut() noexcept {
    m_entries = {};
    m_tick = 0u;
}

usize WidescreenWingRevealTracker::ActiveCount() const noexcept {
    return static_cast<usize>(std::ranges::count_if(m_entries, &Entry::active));
}

WingRevealResult WidescreenWingRevealTracker::Evaluate(u64 draw_id, f32 ndc_x, f32 viewport_aspect,
                                                       bool staged_wing_actor, f32 dt_sec) noexcept {
    if (viewport_aspect <= kCoreAspect4x3 + kWidescreenAspectEps) {
        return WingRevealResult{1.0f, 1.0f, true};
    }
    if (!staged_wing_actor) {
        const f32 alpha = ComputeWidescreenWingAlpha(ndc_x, viewport_aspect, false, false, dt_sec);
        return WingRevealResult{alpha, 1.0f, true};
    }

    ++m_tick;
    usize slot = kMaxWingRevealEntities;
    usize lru_slot = 0u;
    u64 oldest_tick = m_entries[0].last_use_tick;
    for (usize i = 0u; i < kMaxWingRevealEntities; ++i) {
        if (m_entries[i].active && m_entries[i].draw_id == draw_id) {
            slot = i;
            break;
        }
        if (!m_entries[i].active) {
            lru_slot = i;
            oldest_tick = 0u;
        } else if (oldest_tick != 0u && m_entries[i].last_use_tick < oldest_tick) {
            lru_slot = i;
            oldest_tick = m_entries[i].last_use_tick;
        }
    }

    const bool is_new = (slot == kMaxWingRevealEntities);
    if (is_new) slot = lru_slot;
    Entry& entry = m_entries[slot];
    const f32 abs_core_x = std::abs(ndc_x) * (viewport_aspect / kCoreAspect4x3);
    if (is_new) {
        const bool in_core = abs_core_x <= kWingCoreEdgeNdc;
        const f32 init_alpha = in_core ? 1.0f : ComputeWidescreenWingAlpha(ndc_x, viewport_aspect, true, false, dt_sec);
        entry = Entry{draw_id, init_alpha, init_alpha, in_core ? 1.0f : 0.0f, m_tick, in_core, true};
    }
    entry.last_use_tick = m_tick;

    if (!entry.revealed && abs_core_x <= kWingCoreEdgeNdc) {
        entry.revealed = true;
        entry.start_alpha = entry.current_alpha;
        entry.reveal_t = 0.0f;
    }

    if (entry.revealed) {
        const f32 step = dt_sec > 0.0f ? (dt_sec / kDefaultWingRevealDurationSec) : 1.0f;
        entry.reveal_t = std::clamp(entry.reveal_t + step, 0.0f, 1.0f);
        const f32 inv_t = 1.0f - entry.reveal_t;
        const f32 ease_out = 1.0f - inv_t * inv_t;
        entry.current_alpha = entry.start_alpha + (1.0f - entry.start_alpha) * ease_out;
        const f32 rgb_scale = kWingVeilRgbFloor + (1.0f - kWingVeilRgbFloor) * entry.current_alpha;
        return WingRevealResult{entry.current_alpha, rgb_scale, true};
    }

    entry.current_alpha = ComputeWidescreenWingAlpha(ndc_x, viewport_aspect, true, false, dt_sec);
    return WingRevealResult{entry.current_alpha, kWingVeilRgbFloor, false};
}

} // namespace client
