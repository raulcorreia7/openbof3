#include <engine/client/sky_light.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <limits>

namespace {

using namespace client;

[[nodiscard]] bool IsFiniteNonNegative(Vec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && v.x >= 0.0f && v.y >= 0.0f && v.z >= 0.0f;
}

[[nodiscard]] f32 Luma(Vec3 c) noexcept {
    return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
}

TEST_CASE("sky_light: procedural sky radiance responds to time of day and weather") {
    const auto noon_clear = MakeSkyAtmosphereParams(12.0f, WeatherKind::Clear);
    const auto noon_rain = MakeSkyAtmosphereParams(12.0f, WeatherKind::Rain);
    const auto midnight = MakeSkyAtmosphereParams(0.0f, WeatherKind::Clear);

    const Vec3 zenith{0.0f, 1.0f, 0.0f};
    const Vec3 ground{0.0f, -1.0f, 0.0f};

    const Vec3 noon_zen = EvaluateProceduralSky(zenith, noon_clear);
    const Vec3 noon_gnd = EvaluateProceduralSky(ground, noon_clear);
    const Vec3 rain_zen = EvaluateProceduralSky(zenith, noon_rain);
    const Vec3 night_zen = EvaluateProceduralSky(zenith, midnight);

    CHECK(IsFiniteNonNegative(noon_zen));
    CHECK(IsFiniteNonNegative(noon_gnd));
    CHECK(IsFiniteNonNegative(rain_zen));
    CHECK(IsFiniteNonNegative(night_zen));

    CHECK(Luma(noon_zen) > Luma(night_zen));
    CHECK(Luma(noon_zen) > Luma(noon_gnd));
    CHECK(noon_rain.overcast > noon_clear.overcast);
    CHECK(noon_rain.sun_intensity < noon_clear.sun_intensity);
    CHECK(noon_zen.z > noon_zen.x);
    CHECK(rain_zen.z - rain_zen.x < noon_zen.z - noon_zen.x);
}

TEST_CASE("sky_light: 3-band L2 SH projection produces sane hemisphere irradiance") {
    SkyLightProbe noon_probe;
    noon_probe.ConfigureTimeOfDay(12.0f, WeatherKind::Clear);
    REQUIRE(noon_probe.IsBaked());
    CHECK(noon_probe.ShCoefficients().coeffs.size() == kShL2CoeffCount);

    for (const Vec3& c : noon_probe.ShCoefficients().coeffs) {
        CHECK(std::isfinite(c.x));
        CHECK(std::isfinite(c.y));
        CHECK(std::isfinite(c.z));
    }

    const Vec3 up_irr = noon_probe.EvaluateDiffuseIrradiance(Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 down_irr = noon_probe.EvaluateDiffuseIrradiance(Vec3{0.0f, -1.0f, 0.0f});
    CHECK(IsFiniteNonNegative(up_irr));
    CHECK(IsFiniteNonNegative(down_irr));
    CHECK(Luma(up_irr) > Luma(down_irr));

    SkyLightProbe night_probe;
    night_probe.ConfigureTimeOfDay(2.0f, WeatherKind::Clear);
    const Vec3 night_up = night_probe.EvaluateDiffuseIrradiance(Vec3{0.0f, 1.0f, 0.0f});
    CHECK(IsFiniteNonNegative(night_up));
    CHECK(Luma(up_irr) > Luma(night_up));
}

TEST_CASE("sky_light: roughness-aware specular IBL blends sharp sky to diffuse SH") {
    SkyLightProbe probe;
    probe.ConfigureTimeOfDay(12.0f, WeatherKind::Clear);

    const Vec3 sun_dir = probe.Atmosphere().sun_direction;
    const Vec3 smooth_spec = probe.EvaluateSpecularIbl(sun_dir, 0.0f);
    const Vec3 mid_spec = probe.EvaluateSpecularIbl(sun_dir, 0.5f);
    const Vec3 rough_spec = probe.EvaluateSpecularIbl(sun_dir, 1.0f);

    CHECK(IsFiniteNonNegative(smooth_spec));
    CHECK(IsFiniteNonNegative(mid_spec));
    CHECK(IsFiniteNonNegative(rough_spec));
    CHECK(Luma(smooth_spec) > Luma(mid_spec));
    CHECK(Luma(mid_spec) > Luma(rough_spec));
}

TEST_CASE("sky_light: bent-normal cone aperture and multi-bounce AO bounds") {
    constexpr f32 kNan = std::numeric_limits<f32>::quiet_NaN();

    // Multi-bounce AO stays in [0, 1] and lifts mid-range single-bounce AO.
    CHECK(EvaluateMultiBounceAo(0.0f, 0.5f) == doctest::Approx(0.0f));
    CHECK(EvaluateMultiBounceAo(1.0f, 0.5f) == doctest::Approx(1.0f));
    const f32 mb_mid = EvaluateMultiBounceAo(0.4f, 0.6f);
    CHECK(mb_mid >= 0.4f);
    CHECK(mb_mid <= 1.0f);
    CHECK(EvaluateMultiBounceAo(kNan, kNan) == 0.0f);
    CHECK(EvaluateMultiBounceAo(2.5f, 2.0f) == doctest::Approx(1.0f));

    // Bent-normal visibility responds to alignment and cone aperture.
    const SkyOcclusionSample aligned_open{Vec3{0.0f, 1.0f, 0.0f}, 0.8f, math::kHalfPi, 1.0f};
    const SkyOcclusionSample aligned_narrow{Vec3{0.0f, 1.0f, 0.0f}, 0.8f, 0.2f, 1.0f};
    const SkyOcclusionSample misaligned{Vec3{0.0f, -1.0f, 0.0f}, 0.8f, 0.2f, 1.0f};
    const f32 v_open = EvaluateBentNormalConeVisibility(Vec3{0.0f, 1.0f, 0.0f}, aligned_open);
    const f32 v_narrow = EvaluateBentNormalConeVisibility(Vec3{0.0f, 1.0f, 0.0f}, aligned_narrow);
    const f32 v_mis = EvaluateBentNormalConeVisibility(Vec3{0.0f, 1.0f, 0.0f}, misaligned);
    CHECK(v_open >= 0.0f);
    CHECK(v_open <= 1.0f);
    CHECK(v_narrow >= 0.0f);
    CHECK(v_narrow <= 1.0f);
    CHECK(v_open >= v_narrow);
    CHECK(v_narrow > v_mis);
    CHECK(v_mis >= 0.0f);

    SkyLightProbe probe;
    probe.ConfigureTimeOfDay(14.0f, WeatherKind::Clear);
    const SkyLightingResult open_res =
        probe.EvaluateOccludedSkyLight(Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, 0.3f, 0.5f, aligned_open);
    const SkyOcclusionSample occluded{Vec3{1.0f, 0.0f, 0.0f}, 0.25f, 0.3f, 0.4f};
    const SkyLightingResult occ_res =
        probe.EvaluateOccludedSkyLight(Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, 0.3f, 0.5f, occluded);

    CHECK(IsFiniteNonNegative(open_res.diffuse_irradiance));
    CHECK(IsFiniteNonNegative(open_res.specular_radiance));
    CHECK(IsFiniteNonNegative(occ_res.diffuse_irradiance));
    CHECK(IsFiniteNonNegative(occ_res.specular_radiance));
    CHECK(open_res.combined_sky_occlusion > occ_res.combined_sky_occlusion);
    CHECK(Luma(open_res.diffuse_irradiance) > Luma(occ_res.diffuse_irradiance));
    CHECK(occ_res.combined_sky_occlusion >= 0.0f);
    CHECK(occ_res.combined_sky_occlusion <= 1.0f);
}

} // namespace
