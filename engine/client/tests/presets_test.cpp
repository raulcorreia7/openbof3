#include <engine/client/postfx_presets.hpp>
#include <engine/client/weather_presets.hpp>

#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace client;

TEST_CASE("postfx_presets: builds pass descriptors for all presets") {
    const PostFxChain none = build_postfx_preset(PostFxPresetId::None);
    CHECK(none.passes.empty());
    CHECK(none.name == "none");

    const PostFxChain crt_sub = build_postfx_preset(PostFxPresetId::CrtSubtle);
    REQUIRE(crt_sub.passes.size() == 1u);
    CHECK(crt_sub.passes[0].shader_key == "post_crt");
    CHECK(crt_sub.passes[0].requires_linear_input);

    const PostFxChain crt_hvy = build_postfx_preset(PostFxPresetId::CrtHeavy);
    REQUIRE(crt_hvy.passes.size() == 1u);
    CHECK(crt_hvy.passes[0].param0 > crt_sub.passes[0].param0);

    const PostFxChain lcd = build_postfx_preset(PostFxPresetId::LcdGrid);
    REQUIRE(lcd.passes.size() == 1u);
    CHECK(lcd.passes[0].shader_key == "post_lcd");

    const PostFxChain fsr_bal = build_postfx_preset(PostFxPresetId::Fsr1Balanced, 0.25f);
    REQUIRE(fsr_bal.passes.size() == 2u);
    CHECK(fsr_bal.passes[0].shader_key == "post_fsr_easu");
    CHECK(fsr_bal.passes[1].shader_key == "post_fsr_rcas");

    const PostFxChain fsr_sharp = build_postfx_preset(PostFxPresetId::Fsr1Sharp, 0.20f);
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
    const RenderPacingStep s1 = pacer.advance(half_tick);
    CHECK(s1.sim_ticks == 0u);
    CHECK(s1.should_present);
    CHECK(s1.interp_alpha == doctest::Approx(0.5).epsilon(1e-3));

    const RenderPacingStep s2 = pacer.advance(half_tick);
    CHECK(s2.sim_ticks == 1u);
    CHECK(s2.should_present);
    CHECK(s2.interp_alpha == doctest::Approx(0.0).epsilon(1e-3));

    pacer.configure({
        .sim_hz = 60.0,
        .present_hz = 30.0,
        .mode = PresentRateMode::FixedCap,
        .max_sim_catchup = 6u,
    });
    pacer.reset();
    const RenderPacingStep p1 = pacer.advance(1.0 / 60.0);
    CHECK(p1.sim_ticks == 1u);
    CHECK_FALSE(p1.should_present);
    const RenderPacingStep p2 = pacer.advance(1.0 / 60.0);
    CHECK(p2.sim_ticks == 1u);
    CHECK(p2.should_present);

    const RenderPacingStep nan_step = pacer.advance(std::numeric_limits<f64>::quiet_NaN());
    CHECK(nan_step.sim_ticks == 0u);
    CHECK_FALSE(nan_step.should_present);
}

TEST_CASE("weather_presets: generates presets and drives ParticlePool deterministically") {
    const WeatherPreset clear = make_weather_preset(WeatherKind::Clear, 2.0f);
    CHECK(clear.emitter.spawn_rate == 0.0f);
    CHECK(clear.fog_density == 0.0f);

    const WeatherPreset rain = make_weather_preset(WeatherKind::Rain, 1.5f);
    const WeatherPreset rain_base = make_weather_preset(WeatherKind::Rain, 1.0f);
    CHECK(rain.emitter.spawn_rate > rain_base.emitter.spawn_rate);
    CHECK(rain.emitter.gravity.y < 0.0f);

    const WeatherPreset snow = make_weather_preset(WeatherKind::Snow, 1.0f);
    CHECK(snow.emitter.spawn_rate > 0.0f);
    CHECK(snow.emitter.gravity.y < 0.0f);

    const WeatherPreset embers = make_weather_preset(WeatherKind::Embers, 1.0f);
    CHECK(embers.emitter.emissive_start > 0.0f);
    CHECK(embers.emitter.gravity.y > 0.0f);

    const WeatherPreset dust = make_weather_preset(WeatherKind::Dust, 1.0f);
    CHECK(dust.wind_x > 0.0f);

    const WeatherPreset fog = make_weather_preset(WeatherKind::Fog, 1.0f);
    CHECK(fog.fog_density > dust.fog_density);

    ParticlePool pool;
    pool.reserve(512u);
    core::Xoshiro256PlusPlus rng(1234u);
    for (u32 i = 0; i < 10u; ++i) {
        step_weather_particles(pool, 0.05f, Vec3{0.0f, 8.0f, 0.0f}, rain_base, rng);
    }
    CHECK(pool.live_count() > 0u);

    std::vector<SpriteInstance> billboards;
    pool.emit_billboards(Vec3{0.0f, 2.0f, 10.0f}, billboards);
    CHECK(billboards.size() == pool.live_count());
}

} // namespace
