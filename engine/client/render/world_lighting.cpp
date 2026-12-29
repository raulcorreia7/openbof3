#include <engine/client/render/world_lighting.hpp>
#include <engine/core/math/color.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace client {
namespace {

constexpr f32 kDefaultEmissiveGain = 2.5f;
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
constexpr f32 kShadowSecondaryMinRatio = 0.25f;
constexpr f32 kShadowSecondaryMinOpacity = 0.02f;
constexpr f32 kShadowMaxCastOpacity = 0.54f;
constexpr f32 kShadowMaxContactOpacity = 0.44f;
constexpr f32 kShadowSecondaryOpacityScale = 0.55f;
constexpr f32 kShadowSecondaryLenScale = 0.80f;
constexpr f32 kShadowGlazeSkyWeight = 0.22f;
constexpr f32 kShadowGlazeGroundWeight = 0.12f;
constexpr f32 kShadowGlazeMinRG = 0.02f;
constexpr f32 kShadowGlazeMaxRG = 0.22f;
constexpr f32 kShadowGlazeMinB = 0.04f;
constexpr f32 kShadowGlazeMaxB = 0.28f;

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
    // Clear
    {0.0f, 0.0f, 0.04f, {0.24f, 0.30f, 0.42f}, {0.26f, 0.36f, 0.56f}, {0.20f, 0.18f, 0.15f}, false},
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
    {0.0f, 0.0f, 0.04f, {0.24f, 0.30f, 0.42f}, {0.26f, 0.36f, 0.56f}, {0.20f, 0.18f, 0.15f}, false},
    // Embers
    {0.0f, 0.0f, 0.15f, {0.26f, 0.14f, 0.09f}, {0.34f, 0.20f, 0.12f}, {0.26f, 0.14f, 0.08f}, true},
    // Sandstorm
    {0.0f, 0.52f, 0.28f, {0.48f, 0.35f, 0.20f}, {0.40f, 0.31f, 0.20f}, {0.32f, 0.24f, 0.14f}, true},
    // Crystal
    {0.0f, 0.0f, 0.04f, {0.24f, 0.30f, 0.42f}, {0.20f, 0.34f, 0.46f}, {0.16f, 0.22f, 0.30f}, false},
    // Leaves
    {0.0f, 0.0f, 0.04f, {0.24f, 0.30f, 0.42f}, {0.26f, 0.36f, 0.56f}, {0.20f, 0.18f, 0.15f}, false},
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

[[nodiscard]] Vec3 SafeNormalize3(Vec3 v, Vec3 fallback) noexcept {
    const f32 len_sq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (!std::isfinite(len_sq) || len_sq < kEpsilon * kEpsilon) return fallback;
    const f32 inv = 1.0f / std::sqrt(len_sq);
    return Vec3{v.x * inv, v.y * inv, v.z * inv};
}

[[nodiscard]] Vec2 SafeNormalize2(Vec2 v, Vec2 fallback) noexcept {
    const f32 len_sq = v.x * v.x + v.y * v.y;
    if (!std::isfinite(len_sq) || len_sq < kEpsilon * kEpsilon) return fallback;
    const f32 inv = 1.0f / std::sqrt(len_sq);
    return Vec2{v.x * inv, v.y * inv};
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
        return SafeNormalize3(Vec3{az * kSolarAzScale, elev, kSolarDepthZ}, kDefaultSunDir);
    }
    const Vec3 toward_sun = raw.y < -kEpsilon ? Vec3{-raw.x, -raw.y, -raw.z} : raw;
    return SafeNormalize3(toward_sun, kDefaultSunDir);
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
    if (post.diorama_details) out.light_flags |= kLightFlagDetails;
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
    out.has_explicit_shadow_casters = fx.ActiveShadowCasterCount() > 0u;

    const f32 view_w = static_cast<f32>(out.viewport.x);
    const f32 view_h = static_cast<f32>(out.viewport.y);
    const f32 inv_w = 1.0f / view_w;
    const f32 inv_h = 1.0f / view_h;

    for (const LocalLightSlot& light : fx.LocalLights()) {
        if (!light.active || light.radius <= 0.0f || light.intensity <= 0.0f ||
            out.local_light_count >= kMaxUnifiedLocalLights) {
            continue;
        }
        UnifiedLocalLight& dst = out.local_lights[out.local_light_count++];
        dst.screen_pos = Vec3{light.position.x * inv_w, light.position.y * inv_h, light.position.z};
        dst.screen_radius = std::max(kEpsilon, light.radius * out.light_reach_scale * inv_w);
        dst.linear_color = light.linear_color;
        dst.intensity = light.intensity * out.light_intensity_scale;
        dst.active = true;
    }

    if (out.local_light_count < kMaxUnifiedLocalLights && pool.HasActiveLights()) {
        std::array<ParticleLight, kMaxWeatherParticleLights> plights{};
        const usize pcount = pool.FillParticleLights(plights, view_w);
        for (usize i = 0u; i < pcount && out.local_light_count < kMaxUnifiedLocalLights; ++i) {
            if (!plights[i].enabled || plights[i].radius <= 0.0f || plights[i].intensity <= 0.0f) continue;
            const Vec3 srgb = UnpackRgb24(plights[i].color_rgb);
            UnifiedLocalLight& dst = out.local_lights[out.local_light_count++];
            dst.screen_pos = Vec3{plights[i].x * inv_w, plights[i].y * inv_h, plights[i].view_z};
            dst.screen_radius = std::max(kEpsilon, plights[i].radius * out.light_reach_scale * inv_w);
            dst.linear_color = Vec3{core::SrgbToLinear(srgb.x), core::SrgbToLinear(srgb.y), core::SrgbToLinear(srgb.z)};
            dst.intensity = plights[i].intensity * out.light_intensity_scale;
            dst.active = true;
        }
    }

    return out;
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
    const Vec2 sun_cast_dir = SafeNormalize2(
        Vec2{-lighting.sun_direction.x, lighting.sun_direction.z * kShadowIsoYScale}, kDefaultSunCastDir);
    const f32 sun_weight = lighting.sun_intensity * std::max(kShadowMinSunLuma, Luma(lighting.sun_color));

    Vec2 weighted_dir = sun_cast_dir * sun_weight;
    f32 total_direct = sun_weight;

    f32 strongest_opposing_weight = 0.0f;
    Vec2 strongest_opposing_dir{0.0f, 0.0f};
    for (u32 i = 0u; i < lighting.local_light_count && i < kMaxUnifiedLocalLights; ++i) {
        const UnifiedLocalLight& light = lighting.local_lights[i];
        if (!light.active || light.screen_radius <= kEpsilon || light.intensity <= 0.0f) continue;
        const Vec2 delta_uv{(foot_uv.x - light.screen_pos.x) * aspect, foot_uv.y - light.screen_pos.y};
        const f32 dist = std::sqrt(delta_uv.x * delta_uv.x + delta_uv.y * delta_uv.y);
        const f32 reach = light.screen_radius * kShadowLocalReachMult;
        if (dist >= reach || dist < kEpsilon) continue;
        const f32 t = 1.0f - (dist / reach);
        const f32 atten = t * t;
        const f32 local_weight =
            atten * light.intensity * std::max(kShadowMinLocalLuma, Luma(light.linear_color)) * kShadowLocalBoost;
        const Vec2 away_dir = SafeNormalize2(Vec2{delta_uv.x, delta_uv.y * kShadowIsoYScale}, sun_cast_dir);
        weighted_dir += away_dir * local_weight;
        total_direct += local_weight;

        const f32 alignment = away_dir.x * sun_cast_dir.x + away_dir.y * sun_cast_dir.y;
        if (alignment < kShadowSecondaryDotThreshold && local_weight > strongest_opposing_weight) {
            strongest_opposing_weight = local_weight;
            strongest_opposing_dir = away_dir;
        }
    }

    out.cast_dir_2d = SafeNormalize2(weighted_dir, sun_cast_dir);
    const f32 eff_height = height_px > 0.0f ? height_px : radius_px * 2.0f;
    const f32 elev_stretch =
        std::clamp((1.0f / sun_elev) * kShadowBaseLenScale, kShadowMinLenFactor, kShadowMaxLenFactor);
    out.cast_length_px = std::max(radius_px * kShadowMinRadiusFactor, eff_height * kShadowHeightScale * elev_stretch);

    const f32 ambient_fill = std::max(kShadowMinAmbientLuma, Luma(lighting.ambient_color)) +
                             lighting.gi_strength * Luma(lighting.weather.sky_zenith + lighting.weather.ground_bounce);
    const f32 contrast = total_direct / std::max(kEpsilon, total_direct + ambient_fill);
    const f32 overcast_atten = 1.0f - lighting.weather.overcast * kShadowOvercastAtten;

    const f32 shadow_scale = std::max(0.0f, lighting.shadow_strength_scale);
    out.cast_opacity =
        std::clamp(lighting.shadow_strength * shadow_scale * contrast * overcast_atten * kShadowMaxCastOpacity, 0.0f,
                   kShadowMaxCastOpacity);
    const f32 contact_driver = std::max(
        {lighting.ao_strength, lighting.contact_strength, lighting.shadow_strength * kShadowContactFallbackScale});
    out.contact_opacity =
        std::clamp(contact_driver * shadow_scale * kShadowMaxContactOpacity, 0.0f, kShadowMaxContactOpacity);

    out.shadow_tint = Vec3{
        std::clamp(lighting.weather.sky_zenith.x * kShadowGlazeSkyWeight +
                       lighting.weather.ground_bounce.x * kShadowGlazeGroundWeight,
                   kShadowGlazeMinRG, kShadowGlazeMaxRG),
        std::clamp(lighting.weather.sky_zenith.y * kShadowGlazeSkyWeight +
                       lighting.weather.ground_bounce.y * kShadowGlazeGroundWeight,
                   kShadowGlazeMinRG, kShadowGlazeMaxRG),
        std::clamp(lighting.weather.sky_zenith.z * kShadowGlazeSkyWeight +
                       lighting.weather.ground_bounce.z * kShadowGlazeGroundWeight,
                   kShadowGlazeMinB, kShadowGlazeMaxB),
    };

    if (strongest_opposing_weight > total_direct * kShadowSecondaryMinRatio &&
        out.cast_opacity > kShadowSecondaryMinOpacity) {
        out.has_secondary = true;
        out.secondary_dir_2d = strongest_opposing_dir;
        out.secondary_length_px = out.cast_length_px * kShadowSecondaryLenScale;
        out.secondary_opacity = out.cast_opacity * kShadowSecondaryOpacityScale;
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
    return u;
}

} // namespace client
