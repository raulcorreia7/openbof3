#include <engine/client/hd2d_post.hpp>

#include <cmath>
#include <doctest/doctest.h>

namespace {

using namespace client;

} // namespace

TEST_CASE("hd2d_post builds ordered typed pass plans for all presets") {
    const Hd2dPassPlan classic = PlanHd2dPasses(MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp), 1280u, 720u);
    REQUIRE(classic.passes.size() == 2u);
    CHECK(classic.passes[0].kind == Hd2dPassKind::Tonemap);
    CHECK(classic.passes[1].kind == Hd2dPassKind::CasSharpen);

    const Hd2dPassPlan balanced = PlanHd2dPasses(MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced), 1920u, 1080u);
    REQUIRE(balanced.passes.size() == 6u);
    CHECK(balanced.passes[0].kind == Hd2dPassKind::BloomExtract);
    CHECK(balanced.passes[0].target_width_px == 960u);
    CHECK(balanced.passes[0].target_height_px == 540u);
    CHECK(balanced.passes[0].requires_linear_hdr);
    CHECK(balanced.passes[1].kind == Hd2dPassKind::BloomBlur);
    CHECK(balanced.passes[2].kind == Hd2dPassKind::TiltShiftDof);
    CHECK(balanced.passes[3].kind == Hd2dPassKind::Tonemap);
    CHECK(balanced.passes[3].shader_key == "agx");
    CHECK(balanced.passes[4].kind == Hd2dPassKind::CasSharpen);
    CHECK(balanced.passes[5].kind == Hd2dPassKind::Vignette);

    const Hd2dPassPlan cinematic = PlanHd2dPasses(MakeHd2dPostPreset(Hd2dPresetId::Hd2dCinematic), 2560u, 1080u);
    REQUIRE(cinematic.passes.size() == 6u);
    CHECK(cinematic.passes[3].shader_key == "aces");

    const Hd2dPassPlan low_power = PlanHd2dPasses(MakeHd2dPostPreset(Hd2dPresetId::HandheldLowPower), 1280u, 800u);
    REQUIRE(low_power.passes.size() == 4u);
    CHECK(low_power.passes[0].kind == Hd2dPassKind::BloomExtract);
    CHECK(low_power.passes[2].kind == Hd2dPassKind::Tonemap);
    CHECK(low_power.passes[3].kind == Hd2dPassKind::CasSharpen);

    CHECK(Hd2dPresetName(Hd2dPresetId::Hd2dBalanced) == "hd2d_balanced");
    CHECK(PlanHd2dPasses(MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced), 0u, 720u).passes.empty());
}

TEST_CASE("hd2d_post sanitizes NaN and out-of-range parameters safely") {
    Hd2dPostConfig cfg{};
    cfg.bloom.intensity = NAN;
    cfg.bloom.mip_count = 99u;
    cfg.dof.max_blur_px = 999.0f;
    cfg.tonemap.exposure_ev = -99.0f;
    cfg.cas.sharpness = 5.0f;
    cfg.vignette.intensity = -1.0f;

    const Hd2dPostConfig safe = SanitizeHd2dPostConfig(cfg);
    CHECK(std::isfinite(safe.bloom.intensity));
    CHECK(safe.bloom.mip_count == kMaxBloomMipCount);
    CHECK(safe.dof.max_blur_px <= 32.0f);
    CHECK(safe.tonemap.exposure_ev >= -8.0f);
    CHECK(safe.cas.sharpness == doctest::Approx(1.0f));
    CHECK(safe.vignette.intensity == doctest::Approx(0.0f));
}

TEST_CASE("hd2d_post gates features cleanly across all four GPU capability tiers") {
    const Hd2dPostConfig full = MakeHd2dPostPreset(Hd2dPresetId::Hd2dCinematic);
    const auto make_caps = [](bool hdr, bool compute, bool depth_mrt, bool msaa4x, u32 samplers, bool constrained) {
        return rhi::DeviceCapabilities{
            .max_fragment_samplers = samplers,
            .supports_hdr_float = hdr,
            .supports_compute = compute,
            .supports_depth_mrt = depth_mrt,
            .supports_msaa_4x = msaa4x,
            .is_constrained_backend = constrained,
        };
    };

    const rhi::DeviceCapabilities basic = make_caps(false, false, false, false, 8u, true);
    CHECK(rhi::ClassifyFeatureTier(basic) == rhi::FeatureTier::Basic);
    CHECK(rhi::FeatureTierName(rhi::FeatureTier::Basic) == "basic");
    const Hd2dPostConfig basic_cfg = ResolveEffectivePostConfig(full, basic);
    CHECK_FALSE(basic_cfg.bloom.enabled);
    CHECK_FALSE(basic_cfg.dof.enabled);
    CHECK_FALSE(basic_cfg.vignette.enabled);
    CHECK(basic_cfg.cas.enabled);
    CHECK(basic_cfg.radiance_cascades == LightingQuality::Off);
    CHECK(basic_cfg.soft_shadows == LightingQuality::Off);
    CHECK(basic_cfg.ambient_occlusion == LightingQuality::Off);
    CHECK(basic_cfg.bloom_tier == EffectIntensity::Off);
    CHECK(basic_cfg.rim_lighting == EffectIntensity::Off);
    CHECK(basic_cfg.water_effects == EffectIntensity::Off);

    const rhi::DeviceCapabilities standard = make_caps(true, false, false, false, 8u, false);
    CHECK(rhi::ClassifyFeatureTier(standard) == rhi::FeatureTier::Standard);
    const Hd2dPostConfig standard_cfg = ResolveEffectivePostConfig(full, standard);
    CHECK(standard_cfg.bloom.enabled);
    CHECK(standard_cfg.bloom.mip_count <= 2u);
    CHECK_FALSE(standard_cfg.dof.enabled);
    CHECK(standard_cfg.radiance_cascades == LightingQuality::High);
    CHECK(standard_cfg.soft_shadows == LightingQuality::High);
    CHECK(standard_cfg.ambient_occlusion == LightingQuality::Off);
    CHECK(standard_cfg.depth_fog == EffectIntensity::Off);
    CHECK(standard_cfg.rim_lighting == EffectIntensity::Balanced);
    CHECK(standard_cfg.scene_detail == EffectIntensity::Balanced);

    const rhi::DeviceCapabilities high = make_caps(true, true, true, false, 8u, false);
    CHECK(rhi::ClassifyFeatureTier(high) == rhi::FeatureTier::High);
    const Hd2dPostConfig high_cfg = ResolveEffectivePostConfig(full, high);
    CHECK(high_cfg.bloom.enabled);
    CHECK(high_cfg.dof.enabled);
    CHECK(high_cfg.vignette.enabled);
    CHECK(high_cfg.bloom.mip_count == full.bloom.mip_count);
    CHECK(high_cfg.radiance_cascades == LightingQuality::Ultra);
    CHECK(high_cfg.soft_shadows == LightingQuality::Ultra);
    CHECK(high_cfg.ambient_occlusion == LightingQuality::Ultra);
    CHECK(high_cfg.bloom_tier == EffectIntensity::Strong);

    const rhi::DeviceCapabilities ultra = make_caps(true, true, true, true, 16u, false);
    CHECK(rhi::ClassifyFeatureTier(ultra) == rhi::FeatureTier::Ultra);
    const Hd2dPostConfig ultra_cfg = ResolveEffectivePostConfig(full, ultra);
    CHECK(ultra_cfg.bloom.enabled);
    CHECK(ultra_cfg.dof.enabled);
    CHECK(ultra_cfg.vignette.enabled);
    CHECK(ultra_cfg.radiance_cascades == LightingQuality::Ultra);
    CHECK(ultra_cfg.soft_shadows == LightingQuality::Ultra);
    CHECK(ultra_cfg.depth_of_field_tier == EffectIntensity::Strong);
    CHECK(EffectIntensityScale(EffectIntensity::Off) == doctest::Approx(0.0f));
    CHECK(EffectIntensityScale(EffectIntensity::Subtle) == doctest::Approx(0.55f));
    CHECK(EffectIntensityScale(EffectIntensity::Balanced) == doctest::Approx(1.0f));
    CHECK(EffectIntensityScale(EffectIntensity::Strong) == doctest::Approx(1.45f));
}
