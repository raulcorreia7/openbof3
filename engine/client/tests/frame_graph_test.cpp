#include <engine/client/editor/platform.hpp>
#include <engine/client/render/frame_graph.hpp>
#include <engine/client/render/vfx_validator.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/client/render/weather_particles.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <stdexcept>

namespace {

using namespace client;
using namespace rhi;
using namespace core::literals;

Device& SharedFrameGraphDevice() {
    static Device dev;
    return dev;
}

TEST_CASE("shader reload follows transitive Slang imports without invalidating siblings") {
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path() / "shader sources";
    const auto cache_dir = (tmp.Path() / "cache").string();
    ShaderCache cache{cache_dir};
    if (!cache.HasSlangCompiler()) {
        MESSAGE("Slang compiler unavailable");
        return;
    }
    const auto path = root / "probe.frag.slang";
    const auto color = root / "color.slang";
    fixtures::WriteTextFile(color, "public float channel() { return 0.125; }");
    fixtures::WriteTextFile(root / "palette.slang", "import color; public float shade() { return channel(); }");
    const ShaderCompileRequest req{
        .shader_id = "probe"_id,
        .source_path = path.string(),
        .source_code = "import palette; [shader(\"fragment\")] float4 main() : SV_Target0 { return float4(shade()); }",
        .target = ShaderTarget::SpirV,
        .stage = ShaderStage::Fragment,
        .include_dir = root.string(),
    };
    fixtures::WriteTextFile(path, req.source_code);
    const auto first = cache.CompileOrLoad(req);
    INFO((first ? "" : first.error()));
    REQUIRE(first);
    fixtures::WriteTextFile(root / "other.slang", "public float other() { return 1.0; }");
    ShaderCache next{cache_dir};
    const auto unrelated = next.CompileOrLoad(req);
    REQUIRE(unrelated);
    CHECK((unrelated->from_cache && next.CompileCount() == 0u));
    fixtures::WriteTextFile(color, "public float channel() { return 0.75; }");
    const auto edited = next.CompileOrLoad(req);
    REQUIRE(edited);
    CHECK((!edited->from_cache && first->ir_blob != edited->ir_blob));
    fixtures::WriteTextFile(color, "public float channel() { return nonexistent(); }");
    const auto broken = next.CompileOrLoad(req);
    REQUIRE_FALSE(broken);
    CHECK(broken.error().contains("nonexistent"));
    fixtures::WriteTextFile(color, "public float channel() { return 0.125; }");
    const auto reverted = next.CompileOrLoad(req);
    REQUIRE(reverted);
    CHECK((reverted->from_cache && first->ir_blob == reverted->ir_blob));
}

TEST_CASE("frame_graph_test: shader_pso_disk_cache, culling_aliasing_hd2d, and rhi_contract") {
    const fixtures::TemporaryDirectory tmp;
    const auto cache_dir = (tmp.Path() / "cache").string();
    ShaderCompileRequest req{"hd2d_billboard"_id, "shaders/hd2d_billboard.slang",
                             "float4 main(float3 pos : POSITION) : SV_Position { return float4(pos, 1.0); }", "main",
                             ShaderTarget::NullIR};
    {
        ShaderCache cache{cache_dir};
        auto c1 = cache.CompileOrLoad(req);
        auto c2 = cache.CompileOrLoad(req);
        REQUIRE((c1 && !c1->from_cache && c2 && c2->from_cache && c1->ir_blob == c2->ir_blob));
    }
    {
        ShaderCache warm{cache_dir};
        auto c3 = warm.CompileOrLoad(req);
        REQUIRE((c3 && c3->from_cache && warm.CompileCount() == 0u && warm.CacheHitCount() == 1u));
    }

    Device& dev = SharedFrameGraphDevice();
    const RHIBackendKind kind = Device::Backend();
    REQUIRE((kind == RHIBackendKind::Null || kind == RHIBackendKind::SDLGPU));

    const Vec3 ldr = AgxTonemap(Vec3{12.0f, 4.0f, 1.0f});
    const Vec3 pbr_mid = KhronosPbrNeutralTonemap(Vec3{0.50f, 0.25f, 0.75f});
    CHECK((ldr.x > 0.0f && ldr.x <= 1.0f && pbr_mid.x == doctest::Approx(0.50f)));

    for (const Vec3 pigment : {Vec3{0.51f, 0.13f, 1.0f}, Vec3{1.0f, 0.21f, 0.03f}, Vec3{0.09f, 1.0f, 0.51f}}) {
        const auto mapped = KhronosPbrNeutralTonemap(pigment * 8.0f);
        const auto peak = std::max({mapped.x, mapped.y, mapped.z});
        REQUIRE((peak > 0.8f && peak < 1.0f));
        CHECK(mapped.x / peak == doctest::Approx(pigment.x));
        CHECK(mapped.y / peak == doctest::Approx(pigment.y));
        CHECK(mapped.z / peak == doctest::Approx(pigment.z));
    }
    const TextureHandle atlas = dev.CreateTexture({2048, 2048, 1, TextureFormat::RGBA8Unorm, "atlas"});
    REQUIRE(dev.Valid(atlas));
    const usize slots_before = dev.BindlessSlotCount();
    const u32 slot = dev.BindTextureBindless(atlas);
    CHECK(slot == slots_before);
    CHECK(dev.BindlessSlotCount() == slots_before + 1u);
    const PipelineHandle terrain_pso = dev.CreatePipeline({"terrain"_id, 0x1111u, "terrain_pso"});
    const PipelineHandle sprite_pso = dev.CreatePipeline({"sprite"_id, 0x2222u, "sprite_pso"});
    const PipelineHandle agx_pso = dev.CreatePipeline({"agx"_id, 0x3333u, "agx_pso"});
    const auto exported = dev.ExportPsoCache(agx_pso);
    REQUIRE((exported.has_value() && dev.LoadPsoCache(*exported)));

    FrameGraph fg;
    const FGResourceHandle dead = fg.CreateTexture({1920, 1080, 1, TextureFormat::RGBA16Float, "dead_tex"});
    fg.AddPass(
        "unused_debug_pass", {{dead, FGAccess::Write}}, false,
        +[](Device&, CommandListHandle) { throw std::runtime_error("dead pass must be culled!"); });
    const FGResourceHandle t1 = fg.CreateTexture({1920, 1080, 1, TextureFormat::RGBA16Float, "early_tmp"});
    const FGResourceHandle t2 = fg.CreateTexture({1920, 1080, 1, TextureFormat::RGBA16Float, "late_tmp"});
    fg.AddPass(
        "pre_pass", {{t1, FGAccess::Write}}, true, +[](Device& d, CommandListHandle c) {
            d.CmdBeginPass(c, {"pre_pass", {}, {}, false, Vec4{0.0f}});
            d.CmdEndPass(c);
        });
    fg.AddPass(
        "post_pass", {{t2, FGAccess::Write}}, true, +[](Device& d, CommandListHandle c) {
            d.CmdBeginPass(c, {"post_pass", {}, {}, false, Vec4{0.0f}});
            d.CmdEndPass(c);
        });

    Hd2dSceneSubmission scene{};
    scene.terrain_meshes.push_back({Mat4{1.0f}, 3600u, terrain_pso});
    scene.billboard_sprites.push_back({Vec3{0.0f, 0.0f, 5.0f}, Vec2{1.0f, 2.0f}, 5.0f, slot});
    scene.sprite_pipeline = sprite_pso;
    scene.agx_pipeline = agx_pso;
    BuildHd2dPipeline(fg, scene);
    const FGCompileResult res = fg.Compile();
    REQUIRE((res.culled_passes == 1u && res.derived_barriers > 0u && res.aliased_resources >= 1u));
    const FrameStats s1 = fg.Execute(dev);
    const FrameStats s2 = fg.Execute(dev);
    REQUIRE(
        (s1.pass_count == 5u && s1.draw_calls == 3u && s1.frame_hash == s2.frame_hash && fg.TransientPoolSize() > 0u));
    fg.ReleaseTransientTextures(dev);

    // Usage key isolation + 5-stage HD-2D pipeline.
    fg.Reset();
    const FGResourceHandle wo = fg.CreateTexture({256, 256, 1, TextureFormat::RGBA8Unorm, "wo", true, false});
    const FGResourceHandle smp = fg.CreateTexture({256, 256, 1, TextureFormat::RGBA8Unorm, "smp", true, true});
    fg.AddPass("p0", {{wo, FGAccess::Write}}, true, +[](Device&, CommandListHandle) {});
    fg.AddPass("p1", {{smp, FGAccess::Write}}, true, +[](Device&, CommandListHandle) {});
    CHECK(fg.Compile().aliased_resources == 0u);

    fg.Reset();
    const TextureHandle fake_swap =
        dev.CreateTexture({320, 240, 1, TextureFormat::RGBA8Unorm, "fake_swap", true, false});
    Hd2dSceneSubmission s5{};
    s5.target_width = 320u;
    s5.target_height = 240u;
    s5.terrain_meshes.push_back({Mat4{1.0f}, 300u, agx_pso});
    s5.billboard_sprites.push_back({Vec3{0.0f}, Vec2{1.0f}, 2.0f, 0u});
    s5.sprite_pipeline = s5.agx_pipeline = s5.mod_post_pipeline = s5.present_pipeline = agx_pso;
    s5.swapchain_target = fake_swap;
    BuildHd2dPipeline(fg, s5);
    const FGCompileResult c5 = fg.Compile();
    const FrameStats st5 = fg.Execute(dev);
    CHECK((c5.alive_passes == 5u && st5.pass_count == 5u && st5.draw_calls == 5u));
    fg.ReleaseTransientTextures(dev);

    // Headless platform & RHI contract guards.
    HeadlessPlatform plat;
    REQUIRE((plat.Initialize(WindowDesc{"HeadlessTest", 1920, 1080, true}) && !plat.ShouldClose()));
    plat.PollEvents();
    CHECK((plat.FramebufferSize().x == 1920u && plat.CurrentDisplayInput().drawable_width == 1920 &&
           plat.CurrentDisplayLayout().IsWidescreen()));
    plat.Shutdown();
    CHECK(plat.ShouldClose());

    const DeviceCapabilities caps = Device::Capabilities();
    CHECK_FALSE(dev.Valid(dev.CreateBuffer({12u, 3u, "bad_stride", BufferUsage::Index})));
    const BufferHandle vb = dev.CreateBuffer({64u, 16u, "vb", BufferUsage::Vertex});
    const BufferHandle ib16 = dev.CreateBuffer({12u, 2u, "ib16", BufferUsage::Index});
    const CommandListHandle cmd = dev.BeginCommandList();
    const std::array<TextureHandle, 1> targets{fake_swap};
    dev.CmdBeginPass(cmd, {"contract_pass", targets, {}, false, Vec4{0.0f}});
    dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    REQUIRE(dev.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));
    CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 0)); // no pipeline
    dev.CmdBindPipeline(cmd, agx_pso);
    CHECK_FALSE(dev.CmdSetScissor(cmd, ScissorRect{-1, 0, 4u, 4u}));
    CHECK_FALSE(dev.CmdPushVertexUniform(cmd, caps.max_vertex_uniform_slots, std::vector<byte>(64u, byte{1u})));
    CHECK_FALSE(dev.CmdDrawIndexed(cmd, 7u, 1u, 0u, 0));
    CHECK(dev.CmdDrawIndexed(cmd, 6u, 2u, 0u, 0));
    dev.CmdEndPass(cmd);
    CHECK(dev.Submit(cmd).draw_calls == 1u);

    dev.DestroyBuffer(ib16);
    dev.DestroyBuffer(vb);
    dev.DestroyTexture(fake_swap);
    dev.DestroyPipeline(terrain_pso);
    dev.DestroyPipeline(sprite_pso);
    dev.DestroyPipeline(agx_pso);
    dev.DestroyTexture(atlas);
}

TEST_CASE("frame_graph_test: weather_priority_camera_guard_combat_auras_and_rumble_gate") {
    const WeatherConfig area_cfg = MakeDefaultWeatherConfig(WeatherPreset::Rain, 0.9f);
    const WeatherConfig global_cfg = MakeDefaultWeatherConfig(WeatherPreset::Snow, 0.8f);
    CHECK_FALSE(ResolveWeatherPriority(true, area_cfg, global_cfg, std::nullopt).enabled);
    CHECK(ResolveWeatherPriority(false, area_cfg, global_cfg, std::nullopt).preset == WeatherPreset::Rain);
    CHECK(ResolveWeatherPriority(false, std::nullopt, global_cfg, std::nullopt).preset == WeatherPreset::Snow);
    CHECK((MapWeatherSettingToConfig(11, 0u).preset == WeatherPreset::Clear &&
           MapWeatherSettingToConfig(11, 1800u).preset == WeatherPreset::Rain));
    CHECK((ResolveWeatherPresetAlias("prism") == WeatherPreset::Crystal &&
           ResolveParticleKindAlias("icicle") == ParticleKind::IceShard));

    WeatherParticlePool pool{};
    pool.Seed(1234u);
    ParticleEmitParams anchored{.kind = ParticleKind::Ember,
                                .count = 1u,
                                .origin_x = 0.5f,
                                .origin_y = 0.5f,
                                .spread_x = 0.0f,
                                .spread_y = 0.0f,
                                .speed = 0.0f,
                                .life_sec = 2.0f,
                                .world_anchored = true};
    REQUIRE(pool.Emit(anchored) == 1u);
    pool.Step(0.05f, WeatherPreset::Clear, 0.0f);
    std::array<WeatherParticleVertex, kVerticesPerWeatherParticle> verts{};
    REQUIRE(pool.FillParticleVertices(verts, 320.0f, 240.0f) == kVerticesPerWeatherParticle);
    const f32 x0 = 0.5f * (verts[0].x + verts[2].x);
    pool.ApplyCameraDelta(47.0f, 0.0f, 320.0f, 240.0f);
    REQUIRE(pool.FillParticleVertices(verts, 320.0f, 240.0f) == kVerticesPerWeatherParticle);
    const f32 x1 = 0.5f * (verts[0].x + verts[2].x);
    CHECK(std::abs((x0 - x1) - 47.0f) < 0.05f);
    pool.ApplyCameraDelta(48.0f, 0.0f, 320.0f, 240.0f); // jump guard ignores >= 48px
    REQUIRE(pool.FillParticleVertices(verts, 320.0f, 240.0f) == kVerticesPerWeatherParticle);
    CHECK(std::abs(0.5f * (verts[0].x + verts[2].x) - x1) < 0.05f);
    pool.EvictWorldAnchored();
    CHECK(pool.ActiveCount() == 0u);

    // Combat aura ranking + event dedup + rumble gate.
    auto mk = [](u32 idx, u8 team, i32 prio, bool active, bool target) {
        CombatAuraCandidate c{};
        c.actor_index = idx;
        c.team = team;
        c.is_active = active;
        c.is_target = target;
        c.alive = c.visible = c.sig.active = true;
        c.sig.priority = prio;
        return c;
    };
    const std::array<CombatAuraCandidate, 6u> party_heavy{{mk(1u, 0u, 5, false, false), mk(2u, 0u, 4, false, false),
                                                           mk(3u, 0u, 3, false, false), mk(4u, 0u, 2, false, false),
                                                           mk(5u, 0u, 1, false, false), mk(20u, 1u, 2, false, false)}};
    std::array<CombatAuraCandidate, kDefaultCombatAuraSlots> out{};
    REQUIRE(SelectTopCombatAuras(party_heavy, out) == kDefaultCombatAuraSlots);
    CHECK((out[0].actor_index == 1u && out[3].actor_index == 20u && out[5].actor_index == 5u &&
           SelectRankedCombatAuras(party_heavy).size() == 6u));
    CHECK(EmitMinimalVitalsFeedback(pool, VitalsFeedbackKind::HpRegen, Vec2{160.0f, 120.0f}, 0.8f).emitted_particles >
          0u);

    VisualFxSystem fx{};
    CHECK((fx.TryConsumeEventSequence(1u) && !fx.TryConsumeEventSequence(1u) && fx.TryConsumeEventSequence(5u) &&
           !fx.TryConsumeEventSequence(3u)));
    for (u32 i = 0u; i < 48u; ++i)
        CHECK(fx.SubmitShadowCaster(ShadowCasterDesc{.radius = 10.0f, .entity_id = 1000u + i, .active = true}));
    CHECK(fx.ActiveShadowCasterCount() == 48u);
    fx.ClearOnSceneCut();
    CHECK((fx.ActiveShadowCasterCount() == 0u && fx.TryConsumeEventSequence(1u)));

    FeedbackGatePolicy gate{};
    CHECK(FilterRumbleOutput(gate, FeedbackCategory::Combat, 0.8f, 0.4f, 120u).active);
    gate.focused = false;
    CHECK_FALSE(FilterRumbleOutput(gate, FeedbackCategory::Combat, 0.8f, 0.4f, 120u).active);
    gate.focused = true;
    gate.vanilla = true;
    CHECK_FALSE(FilterRumbleOutput(gate, FeedbackCategory::Combat, 0.8f, 0.4f, 120u).active);
}

TEST_CASE("frame_graph_test: flash_governor, non_luminous_shift, hitstop, trauma, and erm_haptic_mixer") {
    // XAG 118 / WCAG 2.1 SC 2.3.1 wall-clock flash governor.
    FlashSafetyGovernor gov{};
    const FlashDecision f1 = gov.TryApprove({.wall_clock_sec = 10.00, .intensity = 0.90f, .screen_area_ratio = 0.50f});
    CHECK((f1.allowed && f1.clamped_intensity <= kMaxBattleWavePeakIntensity &&
           f1.clamped_area_ratio < kMaxFlashAreaRatio));
    CHECK(gov.TryApprove({.wall_clock_sec = 10.10, .intensity = 0.80f, .screen_area_ratio = 0.30f}).allowed);
    CHECK(gov.TryApprove({.wall_clock_sec = 10.20, .intensity = 0.70f, .screen_area_ratio = 0.15f}).allowed);
    CHECK_FALSE(gov.TryApprove({.wall_clock_sec = 10.30, .intensity = 0.70f, .screen_area_ratio = 0.10f}).allowed);
    CHECK(gov.FlashesInWindow(10.30) == 3u);
    CHECK(gov.TryApprove({.wall_clock_sec = 11.05, .intensity = 0.60f, .screen_area_ratio = 0.10f}).allowed);
    CHECK_FALSE(
        gov.TryApprove(
               {.wall_clock_sec = 12.00, .intensity = 0.50f, .screen_area_ratio = 0.10f, .flash_reduction = true})
            .allowed);

    // Non-luminous TransformShift invariant.
    VisualFxSystem fx{};
    WeatherParticlePool pool{};
    pool.Seed(42u);
    const VisualViewportCoord anchor = fx.MapScreen(160.0f, 120.0f);
    for (const TransformBeat beat : {TransformBeat::Gather, TransformBeat::Expand, TransformBeat::Settle}) {
        const TransformShiftResult nl = EmitTransformShiftChoreography(
            {.anchor = anchor, .beat = beat, .intensity = 1.5f, .non_luminous = true}, pool, &fx);
        CHECK((nl.emitted_particles > 0u && nl.applied_emissive == 0.0f && nl.impulse_id == 0u && !nl.wave_triggered));
    }
    CHECK((fx.ActiveLocalLightCount() == 0u && fx.ActiveImpactPulseCount() == 0u));

    // Hitstop caps, trauma decay, and ERM haptic mixer.
    KinestheticsState kin{};
    for (int i = 0; i < 3; ++i) kin.TriggerHitstop(HitstopTier::Heavy);
    CHECK(kin.HitstopRemainingMs() <= kMaxHitstopMs);
    kin.AddTrauma({.amount = 0.85f, .distance = 0.0f, .grounded_hit = true});
    const f32 t0 = kin.Trauma();
    kin.Step(0.016f);
    CHECK(
        (kin.ActorFrozen() && kin.Trauma() < t0 && kin.EvaluateShake(1.0f, true, 6.0f).offset_px == Vec2{0.0f, 0.0f}));

    for (u8 i = 0u; i < kHapticCueCount; ++i) {
        const HapticCueDef& def = ResolveHapticCueDef(static_cast<HapticCueKind>(i));
        REQUIRE(def.step_count > 0u);
        for (usize s = 0u; s < def.step_count; ++s)
            if (def.steps[s].low > 0.0f) CHECK(def.steps[s].duration_ms >= kErmSafeLowDurationMs);
    }

    HapticFeedbackMixer mixer{};
    mixer.SetConfig(
        {.enabled = true, .master_strength = 1.0f, .has_trigger_motors = false, .fatigue_governor_enabled = true});
    REQUIRE((mixer.Trigger(HapticCueKind::LightHit, 1.0f) && mixer.Trigger(HapticCueKind::CritImpact, 1.0f)));
    CHECK((mixer.IsAmbientDucked() && !mixer.Trigger(HapticCueKind::RegenMote, 1.0f)));
    const f32 f0 = mixer.FatigueGain();
    for (u32 n = 0u; n < 12u; ++n) {
        (void)mixer.Trigger(HapticCueKind::CritImpact, 1.0f);
        for (u32 step = 0u; step < 10u; ++step) (void)mixer.Step(16.7f);
    }
    CHECK(mixer.FatigueGain() < f0);
}

TEST_CASE("frame_graph_test: vfx_validator_all_25_motifs_anomalies_and_wind_wisps") {
    WorldLightingState baseline{};
    baseline.viewport = kDefaultVfxValidationViewport;
    baseline.shadows_enabled = true;
    baseline.shadow_strength = 0.85f;
    baseline.ao_strength = 0.55f;
    baseline.sun_intensity = 1.0f;
    baseline.ambient_color = Vec3{0.40f, 0.42f, 0.46f};
    const f32 base_opacity = SolveCharacterShadow(Vec2{160.0f, 120.0f}, 14.0f, 28.0f, baseline).cast_opacity;
    REQUIRE(base_opacity > 0.1f);

    std::vector<VfxCatalogEntry> catalog;
    for (usize i = 0u; i < kCombatMotifCount; ++i) {
        const auto motif = static_cast<CombatMotifId>(i);
        VfxCatalogEntry entry{.id = static_cast<u32>(100u + i),
                              .name = Str{CombatMotifName(motif)},
                              .category = "combat",
                              .motif = motif,
                              .non_luminous = (motif == CombatMotifId::VenomCloud),
                              .expected_max_duration_sec = 2.5f,
                              .max_actor_spill_cap = kMaxActorSpillCap};
        const VfxValidationReport report = ValidateVfxEffectRun(entry, baseline);
        CHECK((report.passed && report.anomalies.empty() && report.peak_particles > 0u &&
               report.surviving_particles_post_expiry == 0u &&
               report.min_world_shadow_opacity >= base_opacity - 1.0e-4f));
        catalog.push_back(std::move(entry));
    }
    VfxInspectorSession inspector{};
    inspector.RegisterCatalog(catalog);
    REQUIRE(inspector.SelectById(100u));
    inspector.SetLooping(true);
    inspector.SetPlaying(true);
    inspector.ScrubTo(0.25f);
    VisualFxSystem ifx{};
    WeatherParticlePool ipool{};
    inspector.StepPreview(0.10f, ifx.MapScreen(160.0f, 120.0f), ifx, ipool);
    CHECK((inspector.SelectedIndex() == 0u && inspector.CurrentTimeSec() >= 0.30f));

    // Negative anomaly detection: StrayFloatingRing, ClippedFade, ErasedWorldShadow.
    CHECK(CheckGroundRingAnomaly(Vec2{200.0f, 120.0f}, Vec2{160.0f, 120.0f}, 0.50f, 0.50f, 12.0f)->kind ==
          VfxAnomalyKind::StrayFloatingRing);
    const VfxValidationReport bad_spill = ValidateVfxEffectRun(VfxCatalogEntry{.id = 901u,
                                                                               .name = "spill",
                                                                               .category = "combat",
                                                                               .motif = CombatMotifId::FireBurst,
                                                                               .max_actor_spill_cap = 0.60f},
                                                               baseline);
    CHECK((!bad_spill.passed && !bad_spill.anomalies.empty() &&
           bad_spill.anomalies.front().kind == VfxAnomalyKind::ClippedFade));
    WorldLightingState erased = baseline;
    erased.shadow_strength = 0.20f;
    CHECK(CheckWorldShadowAnomaly(baseline, erased, Vec2{160.0f, 120.0f}, 0.25f)->kind ==
          VfxAnomalyKind::ErasedWorldShadow);

    // AliveWorld cues bounded + wind wisps outdoor/indoor/vanilla/dynamic >1024.
    for (u8 c = 0u; c <= static_cast<u8>(AliveWorldCue::FieldDoorOpen); ++c) {
        const auto desc = MakeAliveWorldCue(static_cast<AliveWorldCue>(c), Vec2{80.0f, 180.0f}, 0.5f);
        CHECK((desc.primary.origin_x == 0.25f && desc.primary.origin_y == 0.75f));
        CHECK((desc.secondary.origin_x == 0.25f && desc.secondary.origin_y == 0.75f));
        CHECK((desc.custom_impulse_peak <= 0.35f && desc.wave.intensity <= 0.14f));
    }
    const auto breeze = ResolveWindWispParams(0.25f, false, false, false);
    const auto indoor = ResolveWindWispParams(0.5f, true, false, false);
    const auto vanilla = ResolveWindWispParams(1.0f, false, true, false);
    CHECK((breeze.active && indoor.wisp_alpha < breeze.wisp_alpha && !vanilla.active));

    WeatherParticlePool wpool{};
    wpool.Seed(77u);
    wpool.SetVanillaDisabled(true);
    wpool.Step(0.5f, WeatherConfig{.gust_strength = 0.8f});
    CHECK(wpool.ActiveCount() == 0u);
    wpool.SetVanillaDisabled(false);
    CHECK(wpool.Emit(ParticleEmitParams{.kind = ParticleKind::WindWisp, .count = 1500u, .life_sec = 2.0f}) == 1500u);
}

} // namespace
