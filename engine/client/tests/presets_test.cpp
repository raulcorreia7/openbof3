#include <engine/client/postfx_presets.hpp>
#include <engine/client/weather_presets.hpp>

#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace client;

TEST_CASE("postfx_presets: builds pass descriptors for all presets") {
    const PostFxChain none = BuildPostfxPreset(PostFxPresetId::None);
    CHECK(none.passes.empty());
    CHECK(none.name == "none");

    const PostFxChain crt_sub = BuildPostfxPreset(PostFxPresetId::CrtSubtle);
    REQUIRE(crt_sub.passes.size() == 1u);
    CHECK(crt_sub.passes[0].shader_key == "post_crt");
    CHECK(crt_sub.passes[0].requires_linear_input);

    const PostFxChain crt_hvy = BuildPostfxPreset(PostFxPresetId::CrtHeavy);
    REQUIRE(crt_hvy.passes.size() == 1u);
    CHECK(crt_hvy.passes[0].param0 > crt_sub.passes[0].param0);

    const PostFxChain lcd = BuildPostfxPreset(PostFxPresetId::LcdGrid);
    REQUIRE(lcd.passes.size() == 1u);
    CHECK(lcd.passes[0].shader_key == "post_lcd");

    const PostFxChain fsr_bal = BuildPostfxPreset(PostFxPresetId::Fsr1Balanced, 0.25f);
    REQUIRE(fsr_bal.passes.size() == 2u);
    CHECK(fsr_bal.passes[0].shader_key == "post_fsr_easu");
    CHECK(fsr_bal.passes[1].shader_key == "post_fsr_rcas");

    const PostFxChain fsr_sharp = BuildPostfxPreset(PostFxPresetId::Fsr1Sharp, 0.20f);
    REQUIRE(fsr_sharp.passes.size() == 2u);
    CHECK(fsr_sharp.passes[1].param0 > fsr_bal.passes[1].param0);
}

TEST_CASE("postfx_presets: decoupled render-rate pacer separates sim and present rates") {
    RenderRatePacer pacer({
        .sim_hz = 60.0,
        .present_hz = 120.0,
        .mode = PresentRateMode::FixedCap,
        .max_sim_catchup = 6u,
    });
    const f64 half_tick = 1.0 / 120.0;
    const RenderPacingStep s1 = pacer.Advance(half_tick);
    CHECK(s1.sim_ticks == 0u);
    CHECK(s1.should_present);
    CHECK(s1.interp_alpha == doctest::Approx(0.5).epsilon(1e-3));

    const RenderPacingStep s2 = pacer.Advance(half_tick);
    CHECK(s2.sim_ticks == 1u);
    CHECK(s2.should_present);
    CHECK(s2.interp_alpha == doctest::Approx(0.0).epsilon(1e-3));

    pacer.Configure({
        .sim_hz = 60.0,
        .present_hz = 30.0,
        .mode = PresentRateMode::FixedCap,
        .max_sim_catchup = 6u,
    });
    pacer.Reset();
    const RenderPacingStep p1 = pacer.Advance(1.0 / 60.0);
    CHECK(p1.sim_ticks == 1u);
    CHECK_FALSE(p1.should_present);
    const RenderPacingStep p2 = pacer.Advance(1.0 / 60.0);
    CHECK(p2.sim_ticks == 1u);
    CHECK(p2.should_present);

    const RenderPacingStep nan_step = pacer.Advance(std::numeric_limits<f64>::quiet_NaN());
    CHECK(nan_step.sim_ticks == 0u);
    CHECK_FALSE(nan_step.should_present);
}

} // namespace
