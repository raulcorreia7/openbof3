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
