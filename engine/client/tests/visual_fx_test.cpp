#include <engine/client/render/visual_fx.hpp>
#include <engine/client/render/weather_particles.hpp>
#include <engine/client/shader_library.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/mount.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <type_traits>
#include <vector>

namespace visual_fx_test_section {

namespace {

using namespace client;
using namespace core;

TEST_CASE("visual_fx_test: zero_alloc_steady_state_step_and_fill") {
    static_assert(std::is_trivially_destructible_v<WeatherParticlePool>);
    static_assert(std::is_trivially_destructible_v<VisualFxSystem>);

    WeatherParticlePool pool;
    pool.Seed(1337u);
    VisualFxSystem fx;
    fx.SetViewportSize(426.0f, 240.0f);

    std::array<WeatherParticleVertex, kMaxWeatherParticles * kVerticesPerWeatherParticle> verts{};
    std::array<ParticleLight, kMaxWeatherParticleLights> lights{};

    static_assert(noexcept(pool.Step(0.016f, WeatherPreset::Embers)));
    static_assert(noexcept(pool.Emit(ParticleEmitParams{})));
    static_assert(noexcept(pool.FillParticleVertices(verts, 426.0f, 240.0f)));
    static_assert(noexcept(pool.FillParticleLights(lights, 426.0f)));
    static_assert(noexcept(fx.Step(0.016f)));
    static_assert(noexcept(fx.Dispatch(VisualMotifDesc{}, pool)));

    usize total_verts = 0u;
    usize total_lights = 0u;
    const VisualViewportCoord anchor = fx.MapScreen(160.0f, 120.0f);
    for (u32 frame = 0u; frame < 120u; ++frame) {
        if ((frame % 15u) == 0u) {
            VisualMotifDesc motif = MakeActiveSpellStreamMotif(anchor, kElementBitFire, 2, true);
            motif.luminance = VisualLuminanceTier::ElementalGlow;
            motif.use_preset_impulse = true;
            motif.impulse_preset = LightImpulsePreset::Fire;
            motif.preset_impulse_scale = 0.8f;
            motif.trigger_wave = true;
            motif.wave = ImpactPulseDesc{
                .screen_x = 160.0f,
                .screen_y = 120.0f,
                .intensity = 0.30f,
                .radius = 54.0f,
                .duration_sec = 0.24f,
                .color_rgb = 0xFF8833u,
                .shockwave = true,
            };
            (void)fx.Dispatch(motif, pool);
        }
        pool.Step(1.0f / 60.0f, WeatherPreset::Embers, 1.0f);
        fx.Step(1.0f / 60.0f);
        CHECK(pool.ActiveCount() <= kMaxWeatherParticles);

        const usize vcount = pool.FillParticleVertices(verts, 426.0f, 240.0f);
        CHECK((vcount % kVerticesPerWeatherParticle) == 0u);
        total_verts += vcount;

        const usize lcount = pool.FillParticleLights(lights, 426.0f);
        CHECK(lcount <= kMaxWeatherParticleLights);
        total_lights += lcount;
    }
    CHECK(total_verts > 0u);
    CHECK(total_lights > 0u);
}

TEST_CASE("visual_fx_test: depth_ordered_layers_and_brightest_lights") {
    WeatherParticlePool pool;
    pool.Seed(42u);

    // Emit foreground first, then background; FillParticleVertices must output Effect before EffectFront.
    CHECK(pool.Emit(ParticleEmitParams{
              .kind = ParticleKind::StarGlimmer,
              .layer = ParticleLayer::EffectFront,
              .count = 2u,
              .origin_x = 0.5f,
              .origin_y = 0.5f,
              .speed = 0.01f,
              .life_sec = 2.0f,
              .emissive = 0.95f,
              .color_rgb = 0xFFE888u,
          }) == 2u);
    CHECK(pool.Emit(ParticleEmitParams{
              .kind = ParticleKind::Ember,
              .layer = ParticleLayer::Effect,
              .count = 3u,
              .origin_x = 0.4f,
              .origin_y = 0.6f,
              .speed = 0.01f,
              .life_sec = 2.0f,
              .emissive = 0.55f,
              .color_rgb = 0xFF6622u,
          }) == 3u);

    pool.Step(0.25f, WeatherPreset::Clear);

    std::array<WeatherParticleVertex, 32u> verts{};
    const usize vcount = pool.FillParticleVertices(verts, 320.0f, 240.0f);
    REQUIRE(vcount == 5u * kVerticesPerWeatherParticle);

    // First 3 quads must be Ember (Effect), last 2 quads must be StarGlimmer (EffectFront).
    for (usize q = 0u; q < 3u; ++q) {
        CHECK(verts[q * kVerticesPerWeatherParticle].kind == doctest::Approx(static_cast<f32>(ParticleKind::Ember)));
    }
    for (usize q = 3u; q < 5u; ++q) {
        CHECK(verts[q * kVerticesPerWeatherParticle].kind ==
              doctest::Approx(static_cast<f32>(ParticleKind::StarGlimmer)));
    }

    // Emit 16 emissive sparks with varying emissive strengths and verify top 8 are sorted descending.
    pool.Clear();
    for (u32 i = 0u; i < 16u; ++i) {
        CHECK(pool.Emit(ParticleEmitParams{
                  .kind = ParticleKind::Ember,
                  .layer = ParticleLayer::Effect,
                  .count = 1u,
                  .origin_x = 0.5f,
                  .origin_y = 0.5f,
                  .speed = 0.0f,
                  .life_sec = 2.0f,
                  .emissive = 0.4f + (static_cast<f32>(i) * 0.1f),
                  .color_rgb = 0xFFAA44u,
              }) == 1u);
    }
    pool.Step(0.3f, WeatherPreset::Clear);
    std::array<ParticleLight, 16u> lights{};
    const usize lcount = pool.FillParticleLights(lights, 320.0f);
    REQUIRE(lcount == kMaxWeatherParticleLights);
    for (usize i = 1u; i < lcount; ++i) {
        CHECK(lights[i - 1u].intensity >= lights[i].intensity);
    }
}

TEST_CASE("visual_fx_test: in_view_culling_and_vanilla_disabled_early_out") {
    WeatherParticlePool pool;
    pool.Seed(7u);
    VisualFxSystem fx;

    const VisualViewportCoord offscreen = fx.MapScreen(-120.0f, 120.0f);
    CHECK_FALSE(offscreen.in_view);

    VisualMotifDesc offscreen_motif =
        MakeMicroPresenceMotif(offscreen, MicroPresenceSpec{.kind = ParticleKind::HolyMote,
                                                            .count = 4u,
                                                            .spread_x = 0.04f,
                                                            .spread_y = 0.04f,
                                                            .speed = 0.1f,
                                                            .size = 1.0f,
                                                            .life_sec = 0.6f,
                                                            .emissive = 0.8f,
                                                            .color_rgb = 0xFFFFFFu});
    offscreen_motif.luminance = VisualLuminanceTier::ElementalGlow;
    offscreen_motif.custom_impulse_peak = 0.2f;
    offscreen_motif.trigger_wave = true;
    offscreen_motif.wave = ImpactPulseDesc{.intensity = 0.3f, .duration_sec = 0.25f};

    const VisualDispatchResult culled = fx.Dispatch(offscreen_motif, pool);
    CHECK(culled.emitted_particles == 0u);
    CHECK(culled.impulse_id == 0u);
    CHECK_FALSE(culled.wave_triggered);
    CHECK(pool.ActiveCount() == 0u);
    CHECK(fx.ActiveImpactPulseCount() == 0u);

    // Enable vanilla_disabled -> early-out even for in-view motifs.
    const VisualViewportCoord onscreen = fx.MapScreen(160.0f, 120.0f);
    CHECK(onscreen.in_view);
    VisualMotifDesc onscreen_motif =
        MakePillarAndGlimmerMotif(onscreen, PillarMotifSpec{.pigment = {0xFFE890u, 0xFF8833u},
                                                            .beam_count = 3u,
                                                            .glimmer_count = 4u,
                                                            .beam_alpha = 0.4f,
                                                            .emissive = 0.8f});
    onscreen_motif.luminance = VisualLuminanceTier::RadiantUltimate;
    onscreen_motif.custom_impulse_peak = 0.2f;
    onscreen_motif.trigger_wave = true;
    onscreen_motif.wave = ImpactPulseDesc{.intensity = 0.35f, .duration_sec = 0.3f};

    fx.SetPolicy(VisualFxPolicy{.vanilla_disabled = true});
    const VisualDispatchResult disabled = fx.Dispatch(onscreen_motif, pool);
    CHECK(disabled.emitted_particles == 0u);
    CHECK(disabled.impulse_id == 0u);
    CHECK_FALSE(disabled.wave_triggered);
    CHECK_FALSE(fx.TriggerImpactPulse(onscreen_motif.wave));

    // Re-enable -> motif dispatches particles, local light impulse, and impact wave.
    fx.SetPolicy(VisualFxPolicy{.vanilla_disabled = false});
    const VisualDispatchResult active = fx.Dispatch(onscreen_motif, pool);
    CHECK(active.emitted_particles == 7u);
    CHECK(active.impulse_id > 0u);
    CHECK(active.wave_triggered);
    CHECK(fx.ActiveLocalLightCount() == 1u);
    CHECK(fx.ActiveImpactPulseCount() == 1u);
}

TEST_CASE("visual_fx_test: impact_pulse_4_slot_ring_attack_decay_and_eviction") {
    // Envelope attack (0.028s) and quadratic decay (pow=2.0).
    CHECK(EvaluateImpactPulseEnvelope(0.0f, 0.228f) == doctest::Approx(0.0f));
    CHECK(EvaluateImpactPulseEnvelope(kImpactPulseAttackSec * 0.5f, 0.228f) == doctest::Approx(0.5f));
    CHECK(EvaluateImpactPulseEnvelope(kImpactPulseAttackSec, 0.228f) == doctest::Approx(1.0f));
    // Halfway through 0.200s decay span -> (0.5)^2 = 0.25.
    CHECK(EvaluateImpactPulseEnvelope(kImpactPulseAttackSec + 0.100f, 0.228f) == doctest::Approx(0.25f));
    CHECK(EvaluateImpactPulseEnvelope(0.228f, 0.228f) == doctest::Approx(0.0f));

    VisualFxSystem fx;
    // Fill all 4 ring slots, step slightly so slot 0 has highest progress.
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.20f, .duration_sec = 0.20f, .color_rgb = 0x111111u}));
    fx.Step(0.05f);
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.30f, .duration_sec = 0.40f, .color_rgb = 0x222222u}));
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.35f, .duration_sec = 0.40f, .color_rgb = 0x333333u}));
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.40f, .duration_sec = 0.40f, .color_rgb = 0x444444u}));
    CHECK(fx.ActiveImpactPulseCount() == kImpactPulseSlotCount);

    // 5th pulse evicts the most-progressed slot (slot 0: 0x111111).
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.50f, .duration_sec = 0.228f, .color_rgb = 0x555555u}));
    CHECK(fx.ActiveImpactPulseCount() == kImpactPulseSlotCount);
    CHECK(fx.ImpactPulses()[0].color_rgb == 0x555555u);

    // Step to attack peak (0.028s) and verify peak query picks slot 0 at full intensity.
    fx.Step(kImpactPulseAttackSec);
    ImpactPulse peak{};
    REQUIRE(fx.QueryPeakImpactPulse(peak));
    CHECK(peak.color_rgb == 0x555555u);
    CHECK(peak.current_intensity == doctest::Approx(0.50f).epsilon(1e-3f));

    // Step halfway through decay of slot 0 -> current_intensity = 0.50 * 0.25 = 0.125.
    fx.Step(0.100f);
    CHECK(fx.ImpactPulses()[0].current_intensity == doctest::Approx(0.125f).epsilon(1e-3f));

    // Step past all durations -> ring drains to 0.
    fx.Step(1.0f);
    CHECK(fx.ActiveImpactPulseCount() == 0u);
    CHECK_FALSE(fx.QueryPeakImpactPulse(peak));
}

TEST_CASE("visual_fx_test: oklab_blue_channel_sign_and_endpoint_accuracy") {
    // Pure sRGB primaries & white/black round-trip cleanly.
    // Crucially, pure green (0, 1, 0) fails catastrophically if LmsToLinear blue M sign is +0.7034 instead of -0.7034.
    const std::array<Vec3, 6u> primaries = {{
        Vec3{0.0f, 0.0f, 0.0f},
        Vec3{1.0f, 1.0f, 1.0f},
        Vec3{1.0f, 0.0f, 0.0f},
        Vec3{0.0f, 1.0f, 0.0f},
        Vec3{0.0f, 0.0f, 1.0f},
        Vec3{0.25f, 0.65f, 0.90f},
    }};
    for (const Vec3& c : primaries) {
        const Vec3 roundtrip = OklabToSrgb(SrgbToOklab(c));
        CHECK(roundtrip.x == doctest::Approx(c.x).epsilon(1e-4f));
        CHECK(roundtrip.y == doctest::Approx(c.y).epsilon(1e-4f));
        CHECK(roundtrip.z == doctest::Approx(c.z).epsilon(1e-4f));
    }

    // Pure green specifically must have near-zero linear blue (no spurious cyan contamination).
    const Vec3 green_linear = OklabToLinearRgb(LinearRgbToOklab(Vec3{0.0f, 1.0f, 0.0f}));
    CHECK(green_linear.x == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(green_linear.y == doctest::Approx(1.0f).epsilon(1e-4f));
    CHECK(green_linear.z == doctest::Approx(0.0f).epsilon(1e-4f));

    // Signed cbrt preservation for out-of-gamut negative linear RGB / LMS coordinates.
    const Vec3 neg_linear{-0.15f, 0.50f, -0.25f};
    const OklabTriplet neg_lab = LinearRgbToOklab(neg_linear);
    CHECK(std::isfinite(neg_lab.l));
    CHECK(std::isfinite(neg_lab.a));
    CHECK(std::isfinite(neg_lab.b));
    const Vec3 neg_roundtrip = OklabToLinearRgb(neg_lab);
    CHECK(neg_roundtrip.x == doctest::Approx(neg_linear.x).epsilon(1e-4f));
    CHECK(neg_roundtrip.y == doctest::Approx(neg_linear.y).epsilon(1e-4f));
    CHECK(neg_roundtrip.z == doctest::Approx(neg_linear.z).epsilon(1e-4f));

    // Endpoint accuracy of LerpOklabSrgb / LerpOklabRgb24.
    const Vec3 warm{1.0f, 0.55f, 0.15f};
    const Vec3 cool{0.20f, 0.60f, 0.95f};
    const Vec3 at0 = LerpOklabSrgb(warm, cool, 0.0f);
    const Vec3 at1 = LerpOklabSrgb(warm, cool, 1.0f);
    CHECK(at0.x == doctest::Approx(warm.x).epsilon(1e-4f));
    CHECK(at0.y == doctest::Approx(warm.y).epsilon(1e-4f));
    CHECK(at0.z == doctest::Approx(warm.z).epsilon(1e-4f));
    CHECK(at1.x == doctest::Approx(cool.x).epsilon(1e-4f));
    CHECK(at1.y == doctest::Approx(cool.y).epsilon(1e-4f));
    CHECK(at1.z == doctest::Approx(cool.z).epsilon(1e-4f));

    CHECK(LerpOklabRgb24(0xFFE07Au, 0x389CF0u, 0.0f) == 0xFFE07Au);
    CHECK(LerpOklabRgb24(0xFFE07Au, 0x389CF0u, 1.0f) == 0x389CF0u);
}

TEST_CASE("visual_fx_test: elemental_signatures_aura_tiers_and_shadow_casters") {
    CHECK(ResolveElementalSignature(kElementBitFire).element == ElementKind::Fire);
    CHECK(ResolveElementalSignature(kElementBitIce).element == ElementKind::Ice);
    CHECK(ResolveElementalSignature(kElementBitThunder).element == ElementKind::Thunder);
    CHECK(ResolveElementalSignature(kElementBitWind).element == ElementKind::Wind);
    CHECK(ResolveElementalSignature(kElementBitHoly).element == ElementKind::Holy);
    CHECK(ResolveElementalSignature(kElementBitEarth).element == ElementKind::Earth);
    CHECK(ResolveElementalSignature(kElementBitArcane).element == ElementKind::Arcane);

    // Aura priority order: Transform(5) > Ward(4) > Stance(3) > StatBuff(2) > Ailment(1).
    const ActorAuraSignature transform = ResolveActorAuraSignature(
        ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagTransform | kAuraFlagWard, .form_or_stat_hint = 4u});
    CHECK(transform.active);
    CHECK(transform.tier == AuraTier::Transform);
    CHECK(transform.priority == 5);

    const ActorAuraSignature ward =
        ResolveActorAuraSignature(ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagWard | kAuraFlagStatBuff});
    CHECK(ward.tier == AuraTier::Ward);
    CHECK(ward.priority == 4);

    const ActorAuraSignature stance = ResolveActorAuraSignature(
        ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagStance, .stance_focused = true});
    CHECK(stance.tier == AuraTier::Stance);
    CHECK(stance.priority == 3);

    const ActorAuraSignature buff = ResolveActorAuraSignature(
        ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagStatBuff, .form_or_stat_hint = 2u});
    CHECK(buff.tier == AuraTier::StatBuff);
    CHECK(buff.priority == 2);

    const ActorAuraSignature ailment =
        ResolveActorAuraSignature(ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagPoisoned});
    CHECK(ailment.tier == AuraTier::Ailment);
    CHECK(ailment.priority == 1);

    // Local light 3-slot cap keeps the 3 brightest lights, and pose-following shadow caster updates in place.
    VisualFxSystem fx;
    CHECK(fx.SubmitLocalLight(LocalLightSlot{.radius = 30.0f, .intensity = 0.2f, .source_id = 1u, .active = true}));
    CHECK(fx.SubmitLocalLight(LocalLightSlot{.radius = 30.0f, .intensity = 0.5f, .source_id = 2u, .active = true}));
    CHECK(fx.SubmitLocalLight(LocalLightSlot{.radius = 30.0f, .intensity = 0.3f, .source_id = 3u, .active = true}));
    CHECK(fx.SubmitLocalLight(LocalLightSlot{.radius = 30.0f, .intensity = 0.9f, .source_id = 4u, .active = true}));
    CHECK(fx.ActiveLocalLightCount() == kMaxLocalLightSlots);
    bool has_weakest = false;
    bool has_strongest = false;
    for (const LocalLightSlot& s : fx.LocalLights()) {
        if (s.source_id == 1u) has_weakest = true;
        if (s.source_id == 4u) has_strongest = true;
    }
    CHECK_FALSE(has_weakest);
    CHECK(has_strongest);

    CHECK(fx.SubmitShadowCaster(ShadowCasterDesc{.anchor_pos = Vec3{10.0f, 20.0f, 0.0f},
                                                 .foot_pos = Vec3{10.0f, 22.0f, 0.0f},
                                                 .radius = 8.0f,
                                                 .entity_id = 77u,
                                                 .active = true}));
    CHECK(fx.SubmitShadowCaster(ShadowCasterDesc{.anchor_pos = Vec3{15.0f, 25.0f, 0.0f},
                                                 .foot_pos = Vec3{15.0f, 27.0f, 0.0f},
                                                 .radius = 8.0f,
                                                 .entity_id = 77u,
                                                 .active = true}));
    CHECK(fx.ActiveShadowCasterCount() == 1u);
    CHECK(fx.ShadowCasters()[0].foot_pos.x == doctest::Approx(15.0f));
}

TEST_CASE("visual_fx_test: weather_presets_toml_parsing") {
    constexpr StrView kToml = R"toml(
schema = 1

[weather]
preset = "Rain"
intensity = 1.25
wind_x = -0.15
wind_y = 0.05
tint = 0x88CCFF
light_gain = 1.5

[area.12]
preset = "Blizzard"
intensity = 1.8
wind_x = -0.45
tint_rgb = 0xDDEEFF

[area.42]
preset = "crystal"
intensity = 0.9
light_gain = 2.0
)toml";

    WeatherPresetTable table{};
    REQUIRE(ParseWeatherPresetsToml(kToml, table));
    CHECK(table.schema == 1u);
    CHECK(table.global.preset == WeatherPreset::Rain);
    CHECK(table.global.intensity == doctest::Approx(1.25f));
    CHECK(table.global.wind_x == doctest::Approx(-0.15f));
    CHECK(table.global.wind_y == doctest::Approx(0.05f));
    CHECK(table.global.tint_rgb == 0x88CCFFu);
    CHECK(table.global.light_gain == doctest::Approx(1.5f));
    CHECK(table.global.enabled);

    REQUIRE(table.area_overrides[12].has_value());
    CHECK(table.area_overrides[12]->preset == WeatherPreset::Blizzard);
    CHECK(table.area_overrides[12]->intensity == doctest::Approx(1.8f));
    CHECK(table.area_overrides[12]->tint_rgb == 0xDDEEFFu);

    REQUIRE(table.area_overrides[42].has_value());
    CHECK(table.area_overrides[42]->preset == WeatherPreset::Crystal);
    CHECK(table.area_overrides[42]->light_gain == doctest::Approx(2.0f));
    CHECK_FALSE(table.area_overrides[7].has_value());

    // Invalid schema version is rejected.
    WeatherPresetTable bad_table{};
    CHECK_FALSE(ParseWeatherPresetsToml("schema = 2\n[weather]\npreset = \"rain\"\n", bad_table));
    CHECK_FALSE(ParseWeatherPresetsToml("not valid = [toml", bad_table));

    // All 11 WeatherPresets and 28 ParticleKinds round-trip through Name <-> Find.
    for (u8 p = 0u; p < kWeatherPresetCount; ++p) {
        const auto preset = static_cast<WeatherPreset>(p);
        const Opt<WeatherPreset> found = FindWeatherPreset(WeatherPresetName(preset));
        REQUIRE(found.has_value());
        CHECK(*found == preset);
    }
    for (u8 k = 0u; k < kParticleKindCount; ++k) {
        const auto kind = static_cast<ParticleKind>(k);
        const Opt<ParticleKind> found = FindParticleKind(ParticleKindName(kind));
        REQUIRE(found.has_value());
        CHECK(*found == kind);
    }
}

} // namespace

} // namespace visual_fx_test_section

namespace shader_library_test_section {

namespace {

using namespace client;
using namespace core;

namespace fs = std::filesystem;

[[nodiscard]] std::vector<byte> ToBytes(StrView text) {
    return std::vector<byte>{reinterpret_cast<const byte*>(text.data()),
                             reinterpret_cast<const byte*>(text.data() + text.size())};
}

void WriteTextFile(const fs::path& target, StrView content) {
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    std::ofstream out(target, std::ios::binary);
    REQUIRE(out.good());
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

} // namespace

TEST_CASE("shader_library embeds all built-in shader modules") {
    CHECK(EmbeddedShaderCount() >= 14u);
    CHECK(FindEmbeddedShader("common/scene_header.glsl").has_value());
    CHECK(FindEmbeddedShader("scene/scene.vert").has_value());
    CHECK(FindEmbeddedShader("scene/world.vert").has_value());
    CHECK(FindEmbeddedShader("post/present_crt.frag").has_value());
    CHECK(FindEmbeddedShader("ui/overlay.frag").has_value());
    CHECK_FALSE(FindEmbeddedShader("missing/nope.frag").has_value());
}

TEST_CASE("shader_library honors dev > vfs > embedded override precedence") {
    const StrView key = "scene/scene.frag";
    const StrView embedded = FindEmbeddedShader(key).value_or(StrView{});
    REQUIRE(!embedded.empty());

    const auto mount = io::MakeMemoryMount({io::NamedBytes{"shaders/scene/scene.frag", ToBytes("// vfs override\n")}});
    REQUIRE(mount.has_value());
    io::Vfs vfs;
    vfs.Add(*mount);

    ShaderResolveResult resolved{};
    CHECK(ResolveShaderSource(ShaderResolveRequest{key, {}, nullptr, embedded}, resolved));
    CHECK_FALSE(resolved.overridden);
    CHECK(resolved.source == embedded);

    CHECK(ResolveShaderSource(ShaderResolveRequest{key, {}, &vfs, embedded}, resolved));
    CHECK(resolved.overridden);
    CHECK(resolved.path == "shaders/scene/scene.frag");
    CHECK(resolved.source == "// vfs override\n");

    const fixtures::TemporaryDirectory tmp;
    WriteTextFile(tmp.Path() / key, "// dev override\n");
    const Str dev_dir = core::PathToUtf8(tmp.Path());

    CHECK(ResolveShaderSource(ShaderResolveRequest{key, dev_dir, &vfs, embedded}, resolved));
    CHECK(resolved.overridden);
    CHECK(resolved.source == "// dev override\n");

    CHECK(ResolveShaderSource(ShaderResolveRequest{"post/present_linear.frag", dev_dir, &vfs, embedded}, resolved));
    CHECK_FALSE(resolved.overridden);
    CHECK(resolved.source == embedded);
}

} // namespace shader_library_test_section
