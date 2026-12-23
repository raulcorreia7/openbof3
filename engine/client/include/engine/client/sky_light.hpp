#pragma once

// Procedural hemisphere Sky Light with 3-band L2 Spherical Harmonics (9 RGB coefficients),
// roughness-aware sky specular IBL, and bent-normal cone aperture + multi-bounce sky occlusion.

#include <engine/base/math.hpp>
#include <engine/base/scalars.hpp>
#include <engine/client/weather_presets.hpp>

#include <array>

namespace client {

using core::f32;
using core::u32;
using core::Vec3;

inline constexpr u32 kShL2CoeffCount = 9u;
inline constexpr u32 kDefaultShSampleCount = 256u;
inline constexpr f32 kDefaultNoonHour = 12.0f;
inline constexpr f32 kDefaultSkyIntensity = 1.0f;
inline constexpr f32 kDefaultSkyOcclusionAlbedo = 0.45f;
inline constexpr f32 kHoursPerDay = 24.0f;
inline constexpr Vec3 kDefaultZenithColor{0.18f, 0.36f, 0.78f};
inline constexpr Vec3 kDefaultHorizonColor{0.62f, 0.76f, 0.92f};
inline constexpr Vec3 kDefaultGroundColor{0.18f, 0.16f, 0.13f};
inline constexpr Vec3 kDefaultSunColor{1.0f, 0.95f, 0.86f};

struct SkyAtmosphereParams {
    f32 time_of_day_hours = kDefaultNoonHour;
    WeatherKind weather = WeatherKind::Clear;
    f32 weather_intensity = 1.0f;
    f32 sky_intensity = kDefaultSkyIntensity;
    Vec3 zenith_color = kDefaultZenithColor;
    Vec3 horizon_color = kDefaultHorizonColor;
    Vec3 ground_color = kDefaultGroundColor;
    Vec3 sun_direction{0.0f, 1.0f, 0.0f};
    Vec3 sun_color = kDefaultSunColor;
    f32 sun_intensity = 2.0f;
    f32 overcast = 0.0f;
};

struct ShL2Coefficients {
    std::array<Vec3, kShL2CoeffCount> coeffs{};

    void Clear() noexcept { coeffs.fill(Vec3{0.0f}); }
};

struct SkyOcclusionSample {
    Vec3 bent_normal{0.0f, 1.0f, 0.0f};
    f32 ao = 1.0f;
    f32 cone_aperture_rad = math::kHalfPi;
    f32 distance_field_ao = 1.0f;
};

struct SkyLightingResult {
    Vec3 diffuse_irradiance{0.0f};
    Vec3 specular_radiance{0.0f};
    f32 bent_normal_visibility = 1.0f;
    f32 multibounce_ao = 1.0f;
    f32 combined_sky_occlusion = 1.0f;
};

// Builds time-of-day and weather-driven procedural sky atmosphere parameters.
[[nodiscard]] SkyAtmosphereParams MakeSkyAtmosphereParams(f32 time_of_day_hours, WeatherKind weather,
                                                          f32 weather_intensity = 1.0f) noexcept;

// Evaluates the procedural hemisphere sky radiance in linear HDR RGB for a world-space direction.
[[nodiscard]] Vec3 EvaluateProceduralSky(Vec3 dir, const SkyAtmosphereParams& params) noexcept;

// Projects the procedural hemisphere sky into 9 RGB L2 Spherical Harmonics coefficients.
[[nodiscard]] ShL2Coefficients BakeSkyShL2(const SkyAtmosphereParams& params,
                                           u32 sample_count = kDefaultShSampleCount) noexcept;

// Evaluates cosine-convolved diffuse irradiance from 3-band L2 SH coefficients.
[[nodiscard]] Vec3 EvaluateShL2Irradiance(const ShL2Coefficients& sh, Vec3 normal) noexcept;

// Jimenez multi-bounce ambient occlusion approximation (bounded in [0, 1] and >= single-bounce AO).
[[nodiscard]] f32 EvaluateMultiBounceAo(f32 single_bounce_ao, f32 scalar_albedo = kDefaultSkyOcclusionAlbedo) noexcept;

// Evaluates bent-normal cone aperture sky visibility against a query direction in [0, 1].
[[nodiscard]] f32 EvaluateBentNormalConeVisibility(Vec3 query_dir, const SkyOcclusionSample& occlusion) noexcept;

class SkyLightProbe {
public:
    SkyLightProbe() = default;

    void Configure(const SkyAtmosphereParams& params, u32 sample_count = kDefaultShSampleCount) noexcept;
    void ConfigureTimeOfDay(f32 time_of_day_hours, WeatherKind weather = WeatherKind::Clear,
                            f32 weather_intensity = 1.0f, u32 sample_count = kDefaultShSampleCount) noexcept;

    [[nodiscard]] Vec3 EvaluateDiffuseIrradiance(Vec3 normal) const noexcept;
    [[nodiscard]] Vec3 EvaluateSpecularIbl(Vec3 reflect_dir, f32 roughness) const noexcept;
    [[nodiscard]] SkyLightingResult EvaluateOccludedSkyLight(Vec3 normal, Vec3 view_dir, f32 roughness,
                                                             f32 scalar_albedo,
                                                             const SkyOcclusionSample& occlusion) const noexcept;

    [[nodiscard]] const SkyAtmosphereParams& Atmosphere() const noexcept { return m_params; }
    [[nodiscard]] const ShL2Coefficients& ShCoefficients() const noexcept { return m_sh; }
    [[nodiscard]] bool IsBaked() const noexcept { return m_baked; }

private:
    SkyAtmosphereParams m_params{};
    ShL2Coefficients m_sh{};
    bool m_baked = false;
};

} // namespace client
