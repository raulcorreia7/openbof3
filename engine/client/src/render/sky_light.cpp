#include <engine/client/sky_light.hpp>

#include <algorithm>
#include <cmath>

namespace client {
namespace {

constexpr f32 kSunriseHour = 6.0f;
constexpr f32 kSunsetHour = 18.0f;
constexpr f32 kDayDurationHours = 12.0f;
constexpr f32 kSunAzimuthStartRad = 0.35f;
constexpr f32 kTwilightSunElev = -0.15f;
constexpr f32 kNightSkyIntensity = 0.14f;
constexpr f32 kTwilightSunIntensity = 0.85f;
constexpr f32 kNoonSunIntensity = 2.6f;
constexpr f32 kNightSunIntensity = 0.12f;
constexpr f32 kMaxWeatherNorm = 4.0f;
constexpr f32 kRainOvercast = 0.72f;
constexpr f32 kSnowOvercast = 0.65f;
constexpr f32 kFogOvercast = 0.85f;
constexpr f32 kDustOvercast = 0.42f;
constexpr f32 kEmbersOvercast = 0.30f;
constexpr u32 kMinShSampleCount = 16u;
constexpr f32 kGoldenAngleRad = 2.399963229728653f;
constexpr f32 kFourPi = 4.0f * math::kPi;

constexpr f32 kShC0 = 0.28209479f;
constexpr f32 kShC1 = 0.48860251f;
constexpr f32 kShC2 = 1.09254843f;
constexpr f32 kShC3 = 0.31539157f;
constexpr f32 kShC4 = 0.54627421f;
constexpr f32 kShZ2Scale = 3.0f;
constexpr f32 kIrradianceA1 = 2.0f / 3.0f;
constexpr f32 kIrradianceA2 = 0.25f;

constexpr f32 kHorizonExp = 0.45f;
constexpr f32 kGroundDarken = 0.55f;
constexpr f32 kSunGlowPower = 8.0f;
constexpr f32 kSunGlowGain = 0.18f;
constexpr f32 kSunDiskMinCos = 0.996f;
constexpr f32 kSunDiskPower = 256.0f;
constexpr f32 kSpecularFadeBase = 0.04f;
constexpr f32 kMinConeAperture = 0.01f;
constexpr f32 kBentNormalBlendBias = 0.35f;

constexpr f32 kMbA0 = 2.0404f;
constexpr f32 kMbA1 = -0.3324f;
constexpr f32 kMbB0 = -4.7951f;
constexpr f32 kMbB1 = 0.6417f;
constexpr f32 kMbC0 = 2.7552f;
constexpr f32 kMbC1 = 0.6903f;

constexpr Vec3 kDayZenith{0.16f, 0.36f, 0.82f};
constexpr Vec3 kDayHorizon{0.62f, 0.78f, 0.96f};
constexpr Vec3 kDayGround{0.20f, 0.17f, 0.13f};
constexpr Vec3 kDaySunColor{1.0f, 0.96f, 0.88f};
constexpr Vec3 kSunsetZenith{0.18f, 0.19f, 0.42f};
constexpr Vec3 kSunsetHorizon{0.92f, 0.44f, 0.22f};
constexpr Vec3 kSunsetGround{0.16f, 0.11f, 0.09f};
constexpr Vec3 kSunsetSunColor{1.0f, 0.52f, 0.24f};
constexpr Vec3 kNightZenith{0.02f, 0.03f, 0.09f};
constexpr Vec3 kNightHorizon{0.05f, 0.07f, 0.14f};
constexpr Vec3 kNightGround{0.015f, 0.018f, 0.028f};
constexpr Vec3 kNightSunColor{0.42f, 0.54f, 0.78f};
constexpr Vec3 kOvercastColor{0.58f, 0.62f, 0.68f};

[[nodiscard]] f32 SanitizeUnit(f32 v) noexcept {
    return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
}

[[nodiscard]] Vec3 SanitizeColor(Vec3 c) noexcept {
    return Vec3{
        std::isfinite(c.x) ? std::max(0.0f, c.x) : 0.0f,
        std::isfinite(c.y) ? std::max(0.0f, c.y) : 0.0f,
        std::isfinite(c.z) ? std::max(0.0f, c.z) : 0.0f,
    };
}

[[nodiscard]] f32 WeatherOvercast(WeatherKind weather, f32 intensity) noexcept {
    f32 base = 0.0f;
    switch (weather) {
    case WeatherKind::Rain:
        base = kRainOvercast;
        break;
    case WeatherKind::Snow:
        base = kSnowOvercast;
        break;
    case WeatherKind::Fog:
        base = kFogOvercast;
        break;
    case WeatherKind::Dust:
        base = kDustOvercast;
        break;
    case WeatherKind::Embers:
        base = kEmbersOvercast;
        break;
    case WeatherKind::Clear:
        break;
    }
    return std::clamp(base * std::min(std::max(0.0f, intensity), 1.0f), 0.0f, 1.0f);
}

[[nodiscard]] std::array<f32, kShL2CoeffCount> EvalShBasis(Vec3 d) noexcept {
    return {
        kShC0,
        kShC1 * d.y,
        kShC1 * d.z,
        kShC1 * d.x,
        kShC2 * d.x * d.y,
        kShC2 * d.y * d.z,
        kShC3 * (kShZ2Scale * d.z * d.z - 1.0f),
        kShC2 * d.x * d.z,
        kShC4 * (d.x * d.x - d.y * d.y),
    };
}

} // namespace

SkyAtmosphereParams MakeSkyAtmosphereParams(f32 time_of_day_hours, WeatherKind weather,
                                            f32 weather_intensity) noexcept {
    SkyAtmosphereParams p{};
    const f32 wrapped = std::isfinite(time_of_day_hours)
                            ? std::fmod(std::fmod(time_of_day_hours, kHoursPerDay) + kHoursPerDay, kHoursPerDay)
                            : kDefaultNoonHour;
    p.time_of_day_hours = wrapped;
    p.weather = weather;
    p.weather_intensity =
        std::isfinite(weather_intensity) ? std::clamp(weather_intensity, 0.0f, kMaxWeatherNorm) : 0.0f;
    p.overcast = WeatherOvercast(weather, p.weather_intensity);

    const f32 day_phase = (wrapped - kSunriseHour) / kDayDurationHours;
    const f32 elevation = std::sin(math::Clamp(day_phase, 0.0f, 1.0f) * math::kPi);
    const f32 sun_angle = (day_phase * math::kPi) + kSunAzimuthStartRad;
    const bool is_day = wrapped >= kSunriseHour && wrapped <= kSunsetHour;
    const f32 sun_elev = is_day ? elevation : kTwilightSunElev;
    const f32 day_w = math::Smoothstep(0.0f, kHorizonExp, sun_elev);
    const f32 twi_w =
        is_day ? (1.0f - day_w) : math::Smoothstep(kTwilightSunElev, 0.0f, std::sin(day_phase * math::kPi));
    const f32 mix_w = std::max(day_w, twi_w);

    const Vec3 overcast_tint = kOvercastColor * math::Lerp(kNightSkyIntensity, 1.0f, day_w);
    p.zenith_color = math::Lerp(math::Lerp(kNightZenith, math::Lerp(kSunsetZenith, kDayZenith, day_w), mix_w),
                                overcast_tint, p.overcast);
    p.horizon_color = math::Lerp(math::Lerp(kNightHorizon, math::Lerp(kSunsetHorizon, kDayHorizon, day_w), mix_w),
                                 overcast_tint, p.overcast);
    p.ground_color = math::Lerp(math::Lerp(kNightGround, math::Lerp(kSunsetGround, kDayGround, day_w), mix_w),
                                overcast_tint * kGroundDarken, p.overcast);

    p.sun_color = is_day ? math::Lerp(kSunsetSunColor, kDaySunColor, day_w) : kNightSunColor;
    p.sun_intensity = (is_day ? math::Lerp(kTwilightSunIntensity, kNoonSunIntensity, day_w) : kNightSunIntensity) *
                      (1.0f - p.overcast * kHorizonExp);
    p.sky_intensity = math::Lerp(kNightSkyIntensity, 1.0f, std::max(day_w, twi_w * 0.5f));

    const f32 elev_rad = is_day ? (sun_elev * math::kHalfPi) : (math::kHalfPi * kGroundDarken);
    const f32 cos_elev = std::cos(elev_rad);
    p.sun_direction =
        math::SafeNormalize(Vec3{std::cos(sun_angle) * cos_elev, std::sin(elev_rad), std::sin(sun_angle) * cos_elev},
                            Vec3{0.0f, 1.0f, 0.0f});
    return p;
}

Vec3 EvaluateProceduralSky(Vec3 dir, const SkyAtmosphereParams& params) noexcept {
    const Vec3 d = math::SafeNormalize(dir, Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 horizon = SanitizeColor(params.horizon_color);
    const f32 sky_scale = std::isfinite(params.sky_intensity) ? std::max(0.0f, params.sky_intensity) : 0.0f;
    Vec3 color = (d.y >= 0.0f) ? math::Lerp(horizon, SanitizeColor(params.zenith_color), std::pow(d.y, kHorizonExp))
                               : math::Lerp(horizon * kGroundDarken, SanitizeColor(params.ground_color),
                                            std::pow(-d.y, kHorizonExp));

    const f32 sun_dot = std::max(0.0f, math::Dot(d, math::SafeNormalize(params.sun_direction, Vec3{0.0f, 1.0f, 0.0f})));
    const f32 sun_strength = std::isfinite(params.sun_intensity) ? std::max(0.0f, params.sun_intensity) : 0.0f;
    const f32 glow = std::pow(sun_dot, kSunGlowPower) * kSunGlowGain;
    const f32 disk = (sun_dot > kSunDiskMinCos) ? std::pow(sun_dot, kSunDiskPower) : 0.0f;
    color += SanitizeColor(params.sun_color) * sun_strength * (glow + disk * (1.0f - SanitizeUnit(params.overcast)));
    return SanitizeColor(color * sky_scale);
}

ShL2Coefficients BakeSkyShL2(const SkyAtmosphereParams& params, u32 sample_count) noexcept {
    ShL2Coefficients out{};
    const u32 count = std::max(sample_count, kMinShSampleCount);
    const f32 inv_count = 1.0f / static_cast<f32>(count);
    const f32 weight = kFourPi * inv_count;
    for (u32 i = 0u; i < count; ++i) {
        const f32 y = 1.0f - (2.0f * (static_cast<f32>(i) + 0.5f) * inv_count);
        const f32 radius = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const f32 phi = kGoldenAngleRad * static_cast<f32>(i);
        const Vec3 dir{std::cos(phi) * radius, y, std::sin(phi) * radius};
        const Vec3 radiance = EvaluateProceduralSky(dir, params) * weight;
        const auto basis = EvalShBasis(dir);
        for (usize c = 0u; c < kShL2CoeffCount; ++c) out.coeffs[c] += radiance * basis[c];
    }
    return out;
}

Vec3 EvaluateShL2Irradiance(const ShL2Coefficients& sh, Vec3 normal) noexcept {
    const auto basis = EvalShBasis(math::SafeNormalize(normal, Vec3{0.0f, 1.0f, 0.0f}));
    constexpr std::array<f32, kShL2CoeffCount> kBandWeights{1.0f,          kIrradianceA1, kIrradianceA1,
                                                            kIrradianceA1, kIrradianceA2, kIrradianceA2,
                                                            kIrradianceA2, kIrradianceA2, kIrradianceA2};
    Vec3 irr{0.0f};
    for (usize c = 0u; c < kShL2CoeffCount; ++c) {
        irr += sh.coeffs[c] * (basis[c] * kBandWeights[c]);
    }
    return SanitizeColor(irr);
}

f32 EvaluateMultiBounceAo(f32 single_bounce_ao, f32 scalar_albedo) noexcept {
    const f32 ao = SanitizeUnit(single_bounce_ao);
    const f32 rho = SanitizeUnit(scalar_albedo);
    const f32 bounced = ((ao * (kMbA0 * rho + kMbA1) + (kMbB0 * rho + kMbB1)) * ao + (kMbC0 * rho + kMbC1)) * ao;
    return std::clamp(std::max(ao, bounced), 0.0f, 1.0f);
}

f32 EvaluateBentNormalConeVisibility(Vec3 query_dir, const SkyOcclusionSample& occlusion) noexcept {
    const Vec3 q = math::SafeNormalize(query_dir, Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 bn = math::SafeNormalize(occlusion.bent_normal, Vec3{0.0f, 1.0f, 0.0f});
    const f32 aperture = std::isfinite(occlusion.cone_aperture_rad)
                             ? std::clamp(occlusion.cone_aperture_rad, kMinConeAperture, math::kHalfPi)
                             : math::kHalfPi;
    const f32 ratio = aperture / math::kHalfPi;
    const f32 align = std::max(0.0f, math::Dot(q, bn));
    const f32 directional = math::Lerp(align, 1.0f, ratio * kBentNormalBlendBias);
    return std::clamp(SanitizeUnit(occlusion.ao) * SanitizeUnit(occlusion.distance_field_ao) *
                          (ratio * directional + (1.0f - ratio) * align),
                      0.0f, 1.0f);
}

void SkyLightProbe::Configure(const SkyAtmosphereParams& params, u32 sample_count) noexcept {
    m_params = params;
    m_sh = BakeSkyShL2(m_params, sample_count);
    m_baked = true;
}

void SkyLightProbe::ConfigureTimeOfDay(f32 time_of_day_hours, WeatherKind weather, f32 weather_intensity,
                                       u32 sample_count) noexcept {
    Configure(MakeSkyAtmosphereParams(time_of_day_hours, weather, weather_intensity), sample_count);
}

Vec3 SkyLightProbe::EvaluateDiffuseIrradiance(Vec3 normal) const noexcept {
    return EvaluateShL2Irradiance(m_sh, normal);
}

Vec3 SkyLightProbe::EvaluateSpecularIbl(Vec3 reflect_dir, f32 roughness) const noexcept {
    const f32 r = SanitizeUnit(roughness);
    const f32 gloss = 1.0f - r;
    const f32 spec_fade = math::Lerp(kSpecularFadeBase, 1.0f, gloss * gloss);
    return SanitizeColor(
        math::Lerp(EvaluateProceduralSky(reflect_dir, m_params), EvaluateShL2Irradiance(m_sh, reflect_dir), r * r) *
        spec_fade);
}

SkyLightingResult SkyLightProbe::EvaluateOccludedSkyLight(Vec3 normal, Vec3 view_dir, f32 roughness, f32 scalar_albedo,
                                                          const SkyOcclusionSample& occlusion) const noexcept {
    const Vec3 n = math::SafeNormalize(normal, Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 v = math::SafeNormalize(view_dir, Vec3{0.0f, 0.0f, 1.0f});
    const Vec3 r = math::SafeNormalize(math::Reflect(-v, n), n);
    const Vec3 bn = math::SafeNormalize(occlusion.bent_normal, n);

    SkyLightingResult out{};
    out.multibounce_ao = EvaluateMultiBounceAo(occlusion.ao, scalar_albedo);
    out.bent_normal_visibility = EvaluateBentNormalConeVisibility(n, occlusion);
    out.combined_sky_occlusion = std::clamp(out.multibounce_ao * SanitizeUnit(occlusion.distance_field_ao) *
                                                math::Lerp(out.bent_normal_visibility, 1.0f, 0.5f),
                                            0.0f, 1.0f);
    out.diffuse_irradiance =
        EvaluateDiffuseIrradiance(math::SafeNormalize(math::Lerp(n, bn, 1.0f - SanitizeUnit(occlusion.ao)), n)) *
        out.combined_sky_occlusion;
    out.specular_radiance = EvaluateSpecularIbl(r, roughness) * EvaluateBentNormalConeVisibility(r, occlusion);
    return out;
}

} // namespace client
