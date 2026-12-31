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

TEST_CASE("frame_graph_test: shader_pso_disk_cache") {
    const fixtures::TemporaryDirectory tmp;
    const auto cache_dir = (tmp.Path() / "cache").string();
    ShaderCompileRequest req{"hd2d_billboard"_id, "shaders/hd2d_billboard.slang",
                             "float4 main(float3 pos : POSITION) : SV_Position { return float4(pos, 1.0); }", "main",
                             ShaderTarget::NullIR};
    {
        ShaderCache cache{cache_dir};
        auto c1 = cache.CompileOrLoad(req);
        REQUIRE((c1 && !c1->from_cache && cache.CompileCount() == 1u && cache.CacheHitCount() == 0u));
        auto c2 = cache.CompileOrLoad(req);
        REQUIRE((c2 && c2->from_cache && cache.CompileCount() == 1u && cache.CacheHitCount() == 1u &&
                 c1->content_hash == c2->content_hash && c1->ir_blob == c2->ir_blob));
    }
    {
        ShaderCache warm{cache_dir};
        auto c3 = warm.CompileOrLoad(req);
        REQUIRE((c3 && c3->from_cache && warm.CompileCount() == 0u && warm.CacheHitCount() == 1u));
    }
}

TEST_CASE("frame_graph_test: culling_aliasing_hd2d_and_5stage_intermediate") {
    Device dev;
    const RHIBackendKind kind = Device::Backend();
    REQUIRE((kind == RHIBackendKind::Null || kind == RHIBackendKind::SDLGPU));

    const TextureHandle atlas = dev.CreateTexture({2048, 2048, 1, TextureFormat::RGBA8Unorm, "atlas"});
    const u32 slot = dev.BindTextureBindless(atlas);
    REQUIRE((dev.Valid(atlas) && dev.BindlessSlotCount() == 1u));

    const PipelineHandle terrain_pso = dev.CreatePipeline({"terrain"_id, 0x1111u, "terrain_pso"});
    const PipelineHandle sprite_pso = dev.CreatePipeline({"sprite"_id, 0x2222u, "sprite_pso"});
    const PipelineHandle agx_pso = dev.CreatePipeline({"agx"_id, 0x3333u, "agx_pso"});
    const auto exported = dev.ExportPsoCache(agx_pso);
    REQUIRE((exported.has_value() && dev.LoadPsoCache(*exported)));

    const Vec3 ldr = AgxTonemap(Vec3{12.0f, 4.0f, 1.0f});
    REQUIRE((ldr.x > 0.0f && ldr.x <= 1.0f && ldr.y > 0.0f && ldr.y <= 1.0f && ldr.z > 0.0f && ldr.z <= 1.0f));
    const Vec3 pbr_black = KhronosPbrNeutralTonemap(Vec3{0.0f, 0.0f, 0.0f});
    const Vec3 pbr_dark = KhronosPbrNeutralTonemap(Vec3{0.015f, 0.015f, 0.015f});
    const Vec3 pbr_mid = KhronosPbrNeutralTonemap(Vec3{0.50f, 0.25f, 0.75f});
    const Vec3 pbr_hi = KhronosPbrNeutralTonemap(Vec3{4.0f, 1.2f, 0.4f});
    CHECK((pbr_black.x == 0.0f && pbr_black.y == 0.0f && pbr_black.z == 0.0f));
    CHECK((pbr_dark.x == doctest::Approx(0.015f) && pbr_mid.x == doctest::Approx(0.50f) &&
           pbr_mid.y == doctest::Approx(0.25f) && pbr_mid.z == doctest::Approx(0.75f)));
    CHECK((pbr_hi.x > 0.80f && pbr_hi.x <= 1.0f && pbr_hi.y > pbr_hi.z));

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
    scene.billboard_sprites.push_back({Vec3{2.0f, 0.0f, 1.0f}, Vec2{1.0f, 2.0f}, 1.0f, slot});
    scene.sprite_pipeline = sprite_pso;
    scene.agx_pipeline = agx_pso;
    BuildHd2dPipeline(fg, scene);

    const FGCompileResult res = fg.Compile();
    REQUIRE((res.culled_passes == 1u && res.derived_barriers > 0u && res.aliased_resources >= 1u));
    const FrameStats s1 = fg.Execute(dev);
    const FrameStats s2 = fg.Execute(dev);
    REQUIRE((s1.pass_count == 5u && s1.draw_calls == 3u && s1.barrier_count == res.derived_barriers));
    REQUIRE((s1.frame_hash == s2.frame_hash && (kind != RHIBackendKind::Null || s1.frame_hash != 0u)));
    CHECK(fg.TransientPoolSize() == res.physical_slots);
    fg.ReleaseTransientTextures(dev);
    CHECK(fg.TransientPoolSize() == 0u);

    // Usage key isolation (sampled=false vs sampled=true must not alias) + 5-stage HD-2D pipeline.
    fg.Reset();
    const FGResourceHandle wo = fg.CreateTexture({256, 256, 1, TextureFormat::RGBA8Unorm, "wo", true, false});
    const FGResourceHandle smp = fg.CreateTexture({256, 256, 1, TextureFormat::RGBA8Unorm, "smp", true, true});
    fg.AddPass("p0", {{wo, FGAccess::Write}}, true, +[](Device&, CommandListHandle) {});
    fg.AddPass("p1", {{smp, FGAccess::Write}}, true, +[](Device&, CommandListHandle) {});
    const FGCompileResult ures = fg.Compile();
    CHECK((ures.aliased_resources == 0u && ures.physical_slots == 2u));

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
    CHECK((c5.alive_passes == 5u && c5.culled_passes == 0u && st5.pass_count == 5u && st5.draw_calls == 5u));

    fg.ReleaseTransientTextures(dev);
    dev.DestroyTexture(fake_swap);
    dev.DestroyPipeline(terrain_pso);
    dev.DestroyPipeline(sprite_pso);
    dev.DestroyPipeline(agx_pso);
    dev.DestroyTexture(atlas);
}

TEST_CASE("frame_graph_test: headless_platform_and_rhi_contract_validation") {
    HeadlessPlatform plat;
    REQUIRE(plat.Initialize(WindowDesc{"HeadlessTest", 1920, 1080, true}));
    REQUIRE((plat.FramebufferSize() == UVec2(1920, 1080) && !plat.ShouldClose()));
    plat.PollEvents();
    plat.Shutdown();
    REQUIRE(plat.ShouldClose());

    Device dev;
    const DeviceCapabilities caps = Device::Capabilities();
    CHECK((caps.max_fragment_samplers >= 8u && caps.max_vertex_uniform_slots >= 4u &&
           caps.max_fragment_uniform_slots >= 4u && caps.max_uniform_slot_bytes >= 64u &&
           caps.supports_instanced_draw && caps.supports_r8_textures && !caps.supports_depth_clamping &&
           !caps.supports_clip_distance && !caps.supports_indirect_draw_first_instance));

    const TextureHandle r8 = dev.CreateTexture({4u, 4u, 1u, TextureFormat::R8Unorm, "r8", false, true});
    const TextureHandle rgba = dev.CreateTexture({4u, 4u, 1u, TextureFormat::RGBA8Unorm, "rgba", true, true});
    REQUIRE((dev.Valid(r8) && dev.Valid(rgba)));
    const std::vector<byte> r8_data(16u, byte{0x7Fu});
    const std::vector<byte> rgba_data(64u, byte{0x44u});
    const std::vector<byte> sentinel{byte{0xDEu}, byte{0xADu}};
    std::vector<byte> dst = sentinel;
    CHECK((dev.UploadTextureR8(r8, r8_data) && !dev.UploadTextureR8(rgba, r8_data) &&
           !dev.UploadTextureRgba8(r8, rgba_data) && !dev.DownloadTextureRgba8(r8, dst) && dst == sentinel));

    CHECK_FALSE(dev.Valid(dev.CreateBuffer({12u, 3u, "bad_stride", BufferUsage::Index})));
    CHECK_FALSE(dev.Valid(dev.CreateBuffer({10u, 4u, "bad_align", BufferUsage::Index})));
    const BufferHandle vb = dev.CreateBuffer({64u, 16u, "vb", BufferUsage::Vertex});
    const BufferHandle ib16 = dev.CreateBuffer({12u, 2u, "ib16", BufferUsage::Index});
    const PipelineHandle pso = dev.CreatePipeline({"idx"_id, 0x42u, "idx"});
    REQUIRE((dev.Valid(vb) && dev.Valid(ib16)));

    const CommandListHandle cmd = dev.BeginCommandList();
    const std::array<TextureHandle, 1> targets{rgba};
    dev.CmdBeginPass(cmd, {"contract_pass", targets, {}, false, Vec4{0.0f}});
    dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    REQUIRE(dev.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));
    CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 0)); // no pipeline yet

    dev.CmdBindPipeline(cmd, pso);
    CHECK((!dev.CmdSetScissor(cmd, ScissorRect{-1, 0, 4u, 4u}) && dev.CmdSetScissor(cmd, ScissorRect{0, 0, 4u, 4u})));

    const std::vector<byte> ok_u(caps.max_uniform_slot_bytes, byte{1u});
    const std::vector<byte> big_u(static_cast<usize>(caps.max_uniform_slot_bytes) + 4u, byte{1u});
    CHECK((dev.CmdPushVertexUniform(cmd, 0u, ok_u) && dev.CmdPushFragmentUniform(cmd, 0u, ok_u) &&
           !dev.CmdPushVertexUniform(cmd, 0u, big_u) && !dev.CmdPushFragmentUniform(cmd, 0u, big_u) &&
           !dev.CmdPushVertexUniform(cmd, caps.max_vertex_uniform_slots, ok_u) &&
           !dev.CmdPushFragmentUniform(cmd, caps.max_fragment_uniform_slots, ok_u)));

    CHECK((!dev.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint32, 0u) &&
           !dev.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 1u) &&
           !dev.CmdBindIndexBuffer(cmd, vb, IndexFormat::Uint16, 0u) &&
           dev.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u)));

    dev.CmdBindVertexBuffer(cmd, ib16, 0u, 0u);
    CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 0));
    dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);

    CHECK((!dev.CmdDrawIndexed(cmd, 7u, 1u, 0u, 0) && !dev.CmdDrawIndexed(cmd, 6u, 0u, 0u, 0) &&
           !dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 4)));
    if (!caps.supports_negative_vertex_offset) CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, -1));
    CHECK(dev.CmdDrawIndexed(cmd, 6u, 2u, 0u, 0));

    dev.CmdEndPass(cmd);
    CHECK(dev.Submit(cmd).draw_calls == 1u);
    dev.DestroyPipeline(pso);
    dev.DestroyBuffer(ib16);
    dev.DestroyBuffer(vb);
    dev.DestroyTexture(rgba);
    dev.DestroyTexture(r8);
}

TEST_CASE("frame_graph_test: weather_priority_settings_aliases_camera_guard_and_catchup") {
    const WeatherConfig area_cfg = MakeDefaultWeatherConfig(WeatherPreset::Rain, 0.9f);
    const WeatherConfig global_cfg = MakeDefaultWeatherConfig(WeatherPreset::Snow, 0.8f);
    const WeatherConfig builtin_cfg = MakeDefaultWeatherConfig(WeatherPreset::Dust, 0.7f);

    const WeatherConfig vanilla_res = ResolveWeatherPriority(true, area_cfg, global_cfg, builtin_cfg);
    CHECK((!vanilla_res.enabled && vanilla_res.preset == WeatherPreset::Clear));
    const WeatherConfig area_res = ResolveWeatherPriority(false, area_cfg, global_cfg, builtin_cfg);
    CHECK((area_res.enabled && area_res.preset == WeatherPreset::Rain));
    const WeatherConfig global_res = ResolveWeatherPriority(false, std::nullopt, global_cfg, builtin_cfg);
    CHECK((global_res.enabled && global_res.preset == WeatherPreset::Snow));
    const WeatherConfig builtin_res = ResolveWeatherPriority(false, std::nullopt, std::nullopt, builtin_cfg);
    CHECK((builtin_res.enabled && builtin_res.preset == WeatherPreset::Dust));
    const WeatherConfig empty_res = ResolveWeatherPriority(false, std::nullopt, std::nullopt, std::nullopt);
    CHECK((!empty_res.enabled && empty_res.preset == WeatherPreset::Clear));

    CHECK(MapWeatherSettingToConfig(0).preset == WeatherPreset::Clear);
    CHECK_FALSE(MapWeatherSettingToConfig(0).enabled);
    CHECK(MapWeatherSettingToConfig(1).preset == WeatherPreset::Rain);
    CHECK(MapWeatherSettingToConfig(2).preset == WeatherPreset::Storm);
    CHECK(MapWeatherSettingToConfig(3).preset == WeatherPreset::Snow);
    CHECK(MapWeatherSettingToConfig(4).preset == WeatherPreset::Blizzard);
    CHECK(MapWeatherSettingToConfig(5).preset == WeatherPreset::Dust);
    CHECK(MapWeatherSettingToConfig(6).preset == WeatherPreset::Fireflies);
    CHECK(MapWeatherSettingToConfig(7).preset == WeatherPreset::Embers);
    CHECK(MapWeatherSettingToConfig(8).preset == WeatherPreset::Sandstorm);

    const WeatherConfig drizzle = MapWeatherSettingToConfig(9);
    CHECK((drizzle.enabled && drizzle.preset == WeatherPreset::Rain && drizzle.intensity > 0.0f &&
           drizzle.intensity < 1.0f));
    const WeatherConfig blizzard = MapWeatherSettingToConfig(10);
    CHECK((blizzard.enabled && blizzard.preset == WeatherPreset::Blizzard));

    constexpr u32 kChangingStepTicks = 1800u;
    CHECK(MapWeatherSettingToConfig(11, 0u).preset == WeatherPreset::Clear);
    CHECK(MapWeatherSettingToConfig(11, kChangingStepTicks).preset == WeatherPreset::Rain);
    CHECK(MapWeatherSettingToConfig(11, kChangingStepTicks * 2u).preset == WeatherPreset::Leaves);
    CHECK(MapWeatherSettingToConfig(11, kChangingStepTicks * 3u).preset == WeatherPreset::Snow);
    CHECK(MapWeatherSettingToConfig(11, kChangingStepTicks * 4u).preset == WeatherPreset::Clear);

    CHECK(ResolveWeatherPresetAlias("prism") == WeatherPreset::Crystal);
    CHECK(ResolveParticleKindAlias("icicle") == ParticleKind::IceShard);

    WeatherParticlePool pool{};
    pool.Seed(1234u);
    constexpr f32 kViewW = 320.0f;
    constexpr f32 kViewH = 240.0f;
    constexpr f32 kValidScrollPx = 47.0f;
    constexpr f32 kJumpScrollPx = 48.0f;
    constexpr f32 kPosEps = 0.05f;
    ParticleEmitParams anchored{};
    anchored.kind = ParticleKind::Ember;
    anchored.count = 1u;
    anchored.origin_x = 0.5f;
    anchored.origin_y = 0.5f;
    anchored.spread_x = 0.0f;
    anchored.spread_y = 0.0f;
    anchored.speed = 0.0f;
    anchored.life_sec = 2.0f;
    anchored.world_anchored = true;
    REQUIRE(pool.Emit(anchored) == 1u);

    pool.Step(0.05f, WeatherPreset::Clear, 0.0f);
    std::array<WeatherParticleVertex, kVerticesPerWeatherParticle> verts{};
    REQUIRE(pool.FillParticleVertices(verts, kViewW, kViewH) == kVerticesPerWeatherParticle);
    const f32 x_before = 0.5f * (verts[0].x + verts[2].x);

    pool.ApplyCameraDelta(kValidScrollPx, 0.0f, kViewW, kViewH);
    REQUIRE(pool.FillParticleVertices(verts, kViewW, kViewH) == kVerticesPerWeatherParticle);
    const f32 x_after_scroll = 0.5f * (verts[0].x + verts[2].x);
    CHECK(std::abs((x_before - x_after_scroll) - kValidScrollPx) < kPosEps);

    pool.ApplyCameraDelta(kJumpScrollPx, 0.0f, kViewW, kViewH);
    REQUIRE(pool.FillParticleVertices(verts, kViewW, kViewH) == kVerticesPerWeatherParticle);
    const f32 x_after_jump_x = 0.5f * (verts[0].x + verts[2].x);
    CHECK(std::abs(x_after_jump_x - x_after_scroll) < kPosEps);

    pool.ApplyCameraDelta(10.0f, -kJumpScrollPx, kViewW, kViewH);
    REQUIRE(pool.FillParticleVertices(verts, kViewW, kViewH) == kVerticesPerWeatherParticle);
    const f32 x_after_jump_y = 0.5f * (verts[0].x + verts[2].x);
    CHECK(std::abs(x_after_jump_y - x_after_scroll) < kPosEps);

    ParticleEmitParams screen_fx = anchored;
    screen_fx.world_anchored = false;
    REQUIRE(pool.Emit(screen_fx) == 1u);
    REQUIRE(pool.ActiveCount() == 2u);
    pool.EvictWorldAnchored();
    CHECK(pool.ActiveCount() == 1u);

    pool.Clear();
    ParticleEmitParams short_life = screen_fx;
    short_life.life_sec = 0.5f;
    ParticleEmitParams long_life = screen_fx;
    long_life.life_sec = 0.8f;
    REQUIRE(pool.Emit(short_life) == 1u);
    REQUIRE(pool.Emit(long_life) == 1u);
    pool.Step(5.0f, WeatherPreset::Clear, 0.0f);
    CHECK(pool.ActiveCount() == 1u);
}

TEST_CASE("frame_graph_test: combat_aura_ranking_event_dedup_and_rumble_gate") {
    const auto make_cand = [](u32 idx, u8 team, i32 priority, bool active, bool target, bool alive = true,
                              bool visible = true, bool map_view = false, bool sig_active = true) {
        CombatAuraCandidate c{};
        c.actor_index = idx;
        c.team = team;
        c.is_active = active;
        c.is_target = target;
        c.alive = alive;
        c.visible = visible;
        c.map_view = map_view;
        c.sig.active = sig_active;
        c.sig.priority = priority;
        return c;
    };

    const std::array<CombatAuraCandidate, 12u> candidates = {{
        make_cand(10u, 0u, 1, false, false),
        make_cand(1u, 0u, 2, false, false),
        make_cand(2u, 0u, 2, false, false),
        make_cand(3u, 0u, 1, true, false),
        make_cand(4u, 0u, 5, false, false, false, true, false, true),
        make_cand(5u, 1u, 1, false, true),
        make_cand(6u, 1u, 4, false, false),
        make_cand(7u, 1u, 4, false, false),
        make_cand(8u, 1u, 3, false, false),
        make_cand(9u, 1u, 5, false, false, true, false, false, true),
        make_cand(11u, 1u, 5, false, false, true, true, true, true),
        make_cand(12u, 1u, 5, false, false, true, true, false, false),
    }};
    std::array<CombatAuraCandidate, kDefaultCombatAuraSlots> out{};
    const usize selected = SelectTopCombatAuras(candidates, out);
    REQUIRE(selected == kDefaultCombatAuraSlots);
    CHECK((out[0].actor_index == 3u && out[1].actor_index == 1u && out[2].actor_index == 2u));
    CHECK((out[3].actor_index == 5u && out[4].actor_index == 6u && out[5].actor_index == 7u));

    // Unbounded combat aura selection scales past 6 slots cleanly.
    const std::vector<CombatAuraCandidate> all_ranked = SelectRankedCombatAuras(candidates);
    CHECK(all_ranked.size() == 8u);

    const std::array<CombatAuraCandidate, 6u> party_heavy = {{
        make_cand(1u, 0u, 5, false, false),
        make_cand(2u, 0u, 4, false, false),
        make_cand(3u, 0u, 3, false, false),
        make_cand(4u, 0u, 2, false, false),
        make_cand(5u, 0u, 1, false, false),
        make_cand(20u, 1u, 2, false, false),
    }};
    const usize backfill_selected = SelectTopCombatAuras(party_heavy, out);
    REQUIRE(backfill_selected == kDefaultCombatAuraSlots);
    CHECK((out[0].actor_index == 1u && out[1].actor_index == 2u && out[2].actor_index == 3u &&
           out[3].actor_index == 20u && out[4].actor_index == 4u && out[5].actor_index == 5u));

    VisualFxSystem fx{};
    VisualFxPolicy policy{};
    policy.flash_reduction = true;
    fx.SetPolicy(policy);
    CHECK(fx.TryConsumeEventSequence(0u));
    CHECK(fx.TryConsumeEventSequence(1u));
    CHECK_FALSE(fx.TryConsumeEventSequence(1u));
    CHECK(fx.TryConsumeEventSequence(5u));
    CHECK_FALSE(fx.TryConsumeEventSequence(3u));

    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.4f, .duration_sec = 0.3f}));
    CHECK(
        fx.SubmitLocalLight(LocalLightSlot{.radius = 32.0f, .intensity = 0.5f, .duration_sec = 0.5f, .active = true}));
    CHECK(fx.SubmitShadowCaster(ShadowCasterDesc{.radius = 12.0f, .entity_id = 7u, .active = true}));
    REQUIRE(
        (fx.ActiveImpactPulseCount() == 1u && fx.ActiveLocalLightCount() == 1u && fx.ActiveShadowCasterCount() == 1u));

    fx.ClearOnSceneCut();
    CHECK(
        (fx.ActiveImpactPulseCount() == 0u && fx.ActiveLocalLightCount() == 0u && fx.ActiveShadowCasterCount() == 0u));
    CHECK(fx.Policy().flash_reduction);
    CHECK(fx.TryConsumeEventSequence(1u));

    FeedbackGatePolicy gate{};
    const FilteredRumble base = FilterRumbleOutput(gate, FeedbackCategory::Combat, 0.8f, 0.4f, 120u);
    CHECK((base.active && std::abs(base.low_frequency - 0.8f) < 1.0e-5f &&
           std::abs(base.high_frequency - 0.4f) < 1.0e-5f && base.duration_ms == 120u));

    gate.focused = false;
    CHECK_FALSE(FilterRumbleOutput(gate, FeedbackCategory::Combat, 0.8f, 0.4f, 120u).active);
    gate.focused = true;
    gate.vanilla = true;
    CHECK_FALSE(FilterRumbleOutput(gate, FeedbackCategory::Combat, 0.8f, 0.4f, 120u).active);
    gate.vanilla = false;
    gate.resimulating = true;
    CHECK_FALSE(FilterRumbleOutput(gate, FeedbackCategory::Combat, 0.8f, 0.4f, 120u).active);
    gate.resimulating = false;
    gate.field_vib = false;
    CHECK_FALSE(FilterRumbleOutput(gate, FeedbackCategory::Field, 0.8f, 0.4f, 120u).active);
    gate.field_vib = true;
    gate.vibration_strength = 0.5f;
    const FilteredRumble scaled = FilterRumbleOutput(gate, FeedbackCategory::Ui, 0.8f, 0.4f, 90u);
    CHECK((scaled.active && std::abs(scaled.low_frequency - 0.4f) < 1.0e-5f &&
           std::abs(scaled.high_frequency - 0.2f) < 1.0e-5f && scaled.duration_ms == 90u));
}

TEST_CASE("frame_graph_test: okabe_ito_palettes_caps_flash_governor_and_transform_shift") {
    CHECK(kMaxLocalLightSlots == 64u);
    CHECK(kInitialShadowCasterReserve == 32u);
    {
        VisualFxSystem unbounded_fx{};
        for (u32 i = 0u; i < 48u; ++i) {
            CHECK(unbounded_fx.SubmitShadowCaster(
                ShadowCasterDesc{.radius = 10.0f, .entity_id = 1000u + i, .active = true}));
        }
        CHECK(unbounded_fx.ActiveShadowCasterCount() == 48u);
    }
    CHECK((kOkabeHealRgb == 0x009E73u && kOkabeDamageRgb == 0xD55E00u && kOkabeCritRgb == 0xF0E442u &&
           kOkabeApLightRgb == 0x56B4E9u && kOkabeApDeepRgb == 0x0072B2u && kOkabePoisonRgb == 0xCC79A7u &&
           kOkabeGoldRgb == 0xFFF4C8u));
    CHECK((kMaxRegenParticles == 5u && kMaxHealApParticles == 10u && kMaxCritWeakParticles == 14u &&
           kMaxIdleAuraMotes == 2u));

    const ActorAuraSignature poison_aura =
        ResolveActorAuraSignature({.aura_flags = kAuraFlagActive | kAuraFlagPoisoned});
    CHECK((poison_aura.active && poison_aura.pigment.start_rgb == kOkabePoisonRgb &&
           poison_aura.pigment.end_rgb == 0x7A3E68u && poison_aura.pigment.start_rgb != kOkabeHealRgb));

    WeatherParticlePool pool{};
    pool.Seed(42u);
    const VitalsFeedbackResult regen =
        EmitMinimalVitalsFeedback(pool, VitalsFeedbackKind::HpRegen, Vec2{160.0f, 120.0f}, 1.0f);
    CHECK((regen.emitted_particles == 4u && regen.light_impulse_intensity <= kMaxRegenImpulseIntensity &&
           regen.start_rgb == kOkabeHealRgb && regen.end_rgb == kOkabeRegenEndRgb));
    const VitalsFeedbackResult regen_hi =
        EmitMinimalVitalsFeedback(pool, VitalsFeedbackKind::HpRegen, Vec2{160.0f, 120.0f}, 5.0f);
    CHECK((regen_hi.emitted_particles <= kMaxRegenParticles &&
           regen_hi.light_impulse_intensity <= kMaxRegenImpulseIntensity));

    const VitalsFeedbackResult heal =
        EmitMinimalVitalsFeedback(pool, VitalsFeedbackKind::Heal, Vec2{160.0f, 120.0f}, 5.0f);
    CHECK((heal.emitted_particles <= kMaxHealApParticles && heal.start_rgb == kOkabeHealRgb));

    const VitalsFeedbackResult ap =
        EmitMinimalVitalsFeedback(pool, VitalsFeedbackKind::ApRestore, Vec2{160.0f, 120.0f}, 5.0f);
    CHECK((ap.emitted_particles <= kMaxHealApParticles && ap.start_rgb == kOkabeApLightRgb &&
           ap.end_rgb == kOkabeApDeepRgb));

    const VitalsFeedbackResult poison =
        EmitMinimalVitalsFeedback(pool, VitalsFeedbackKind::PoisonDrain, Vec2{160.0f, 120.0f}, 5.0f);
    CHECK((poison.emitted_particles <= kMaxHealApParticles && poison.start_rgb == kOkabePoisonRgb));

    const VitalsFeedbackResult crit =
        EmitMinimalVitalsFeedback(pool, VitalsFeedbackKind::Critical, Vec2{160.0f, 120.0f}, 5.0f);
    CHECK((crit.emitted_particles <= kMaxCritWeakParticles && crit.start_rgb == kOkabeCritRgb));

    // XAG 118 / WCAG 2.1 SC 2.3.1 wall-clock flash governor (even at 4x turbo).
    FlashSafetyGovernor gov{};
    const FlashDecision f1 = gov.TryApprove({.wall_clock_sec = 10.00, .intensity = 0.90f, .screen_area_ratio = 0.50f});
    const FlashDecision f2 = gov.TryApprove({.wall_clock_sec = 10.10, .intensity = 0.80f, .screen_area_ratio = 0.30f});
    const FlashDecision f3 = gov.TryApprove({.wall_clock_sec = 10.20, .intensity = 0.70f, .screen_area_ratio = 0.15f});
    const FlashDecision f4 = gov.TryApprove({.wall_clock_sec = 10.30, .intensity = 0.70f, .screen_area_ratio = 0.10f});
    CHECK((f1.allowed && f1.clamped_intensity <= kMaxBattleWavePeakIntensity &&
           f1.clamped_area_ratio < kMaxFlashAreaRatio));
    CHECK((f2.allowed && f3.allowed && !f4.allowed && gov.FlashesInWindow(10.30) == 3u));
    const FlashDecision f5 = gov.TryApprove({.wall_clock_sec = 11.05, .intensity = 0.60f, .screen_area_ratio = 0.10f});
    CHECK(f5.allowed);
    CHECK_FALSE(
        gov.TryApprove(
               {.wall_clock_sec = 12.00, .intensity = 0.50f, .screen_area_ratio = 0.10f, .flash_reduction = true})
            .allowed);

    // 3-beat TransformShift choreography & strict non-luminous invariant.
    VisualFxSystem fx{};
    const VisualViewportCoord anchor = fx.MapScreen(160.0f, 120.0f);
    pool.Clear();
    const TransformShiftResult b1 =
        EmitTransformShiftChoreography({.anchor = anchor, .beat = TransformBeat::Gather}, pool, &fx);
    const TransformShiftResult b2 =
        EmitTransformShiftChoreography({.anchor = anchor, .beat = TransformBeat::Expand}, pool, &fx);
    const TransformShiftResult b3 =
        EmitTransformShiftChoreography({.anchor = anchor, .beat = TransformBeat::Settle}, pool, &fx);
    CHECK((b1.emitted_particles > 0u && b2.emitted_particles > 0u && b3.emitted_particles > 0u));
    CHECK((b2.impulse_id != 0u && b2.wave_triggered && b2.applied_wave_peak <= kMaxBattleWavePeakIntensity));

    fx.Reset();
    pool.Clear();
    for (const TransformBeat beat : {TransformBeat::Gather, TransformBeat::Expand, TransformBeat::Settle}) {
        const TransformShiftResult nl = EmitTransformShiftChoreography(
            {.anchor = anchor, .beat = beat, .intensity = 1.5f, .non_luminous = true}, pool, &fx);
        CHECK((nl.emitted_particles > 0u && nl.applied_emissive == 0.0f && nl.impulse_id == 0u && !nl.wave_triggered));
    }
    CHECK((fx.ActiveLocalLightCount() == 0u && fx.ActiveImpactPulseCount() == 0u));
    pool.Step(0.05f, WeatherPreset::Clear);
    std::array<WeatherParticleVertex, 256u> verts{};
    const usize vcount = pool.FillParticleVertices(verts, 320.0f, 240.0f);
    REQUIRE(vcount > 0u);
    for (usize i = 0u; i < vcount; ++i) {
        CHECK(verts[i].emissive == 0.0f);
    }
}

TEST_CASE("frame_graph_test: hitstop_trauma_shake_and_erm_haptic_mixer") {
    KinestheticsState kin{};
    CHECK_FALSE(kin.ActorFrozen());
    kin.TriggerHitstop(HitstopTier::Light);
    CHECK((kin.ActorFrozen() && kin.HitstopRemainingMs() == doctest::Approx(42.0f)));
    kin.TriggerHitstop(HitstopTier::Light);
    kin.TriggerHitstop(HitstopTier::Light);
    CHECK(kin.HitstopRemainingMs() <= kHitstopLightComboCapMs + 1.0e-3f);

    kin.Reset();
    kin.TriggerHitstop(HitstopTier::Heavy);
    kin.TriggerHitstop(HitstopTier::Heavy);
    kin.TriggerHitstop(HitstopTier::Heavy);
    CHECK(kin.HitstopRemainingMs() <= kMaxHitstopMs);

    // Trauma ticks and decays smoothly even while actors are frozen in hitstop.
    kin.AddTrauma({.amount = 0.85f, .distance = 0.0f, .grounded_hit = true});
    const f32 trauma_before = kin.Trauma();
    const TraumaShakeOutput s0 = kin.EvaluateShake(1.0f, false, 6.0f);
    kin.Step(0.016f);
    const TraumaShakeOutput s1 = kin.EvaluateShake(1.0f, false, 6.0f);
    CHECK((kin.ActorFrozen() && kin.Trauma() < trauma_before));
    CHECK((std::abs(s0.offset_px.x) <= 6.0f && std::abs(s0.offset_px.y) <= 6.0f));
    CHECK((std::abs(s1.offset_px.x) <= 6.0f && std::abs(s1.offset_px.y) <= 6.0f));
    CHECK(kin.EvaluateShake(0.0f, false, 6.0f).offset_px == Vec2{0.0f, 0.0f});
    CHECK(kin.EvaluateShake(1.0f, true, 6.0f).offset_px == Vec2{0.0f, 0.0f});

    // ERM-safe HapticCueDef table invariants across all 8 cues.
    for (u8 i = 0u; i < kHapticCueCount; ++i) {
        const auto kind = static_cast<HapticCueKind>(i);
        const HapticCueDef& def = ResolveHapticCueDef(kind);
        REQUIRE(def.step_count > 0u);
        bool uses_low = false;
        for (usize s = 0u; s < def.step_count; ++s) {
            if (def.steps[s].low > 0.0f) {
                uses_low = true;
                CHECK(def.steps[s].duration_ms >= kErmSafeLowDurationMs);
            }
            if (def.steps[s].duration_ms < kErmMinLowDurationMs) {
                CHECK(def.steps[s].low == 0.0f);
            }
        }
        CHECK(def.cooldown_ms >= (uses_low ? kHapticMinLfCooldownMs : kHapticMinHfCooldownMs));
    }
    CHECK((ResolveHapticCueDef(HapticCueKind::TransformShift).step_count == 6u &&
           ResolveHapticCueDef(HapticCueKind::TransformShift).cooldown_ms == doctest::Approx(500.0f)));
    CHECK(ResolveHapticCueDef(HapticCueKind::TransformRevert).cooldown_ms == doctest::Approx(300.0f));

    // 2-motor pad trigger fold (+0.35 * max(trigL, trigR)), priority preemption, cooldowns, ducking, stop frame.
    HapticFeedbackMixer mixer{};
    mixer.SetConfig(
        {.enabled = true, .master_strength = 1.0f, .has_trigger_motors = false, .fatigue_governor_enabled = true});
    REQUIRE(mixer.Trigger(HapticCueKind::UiTick, 1.0f));
    CHECK_FALSE(mixer.Trigger(HapticCueKind::UiTick, 1.0f)); // cooldown blocks immediate retrigger
    const HapticMotorFrame ui_frame = mixer.Step(16.7f);
    CHECK((ui_frame.active && ui_frame.low_u16 == 0u && ui_frame.high_u16 > 0u && ui_frame.trigger_l_u16 == 0u));
    const HapticMotorFrame stop_frame = mixer.Step(16.7f);
    CHECK((!stop_frame.active && stop_frame.is_stop_frame && stop_frame.low_u16 == 0u && stop_frame.high_u16 == 0u &&
           stop_frame.trigger_l_u16 == 0u && stop_frame.trigger_r_u16 == 0u));

    // Trigger fold verification on LightHit (high=0.55, trig=0.20 => folded high = 0.55 + 0.07 = 0.62).
    mixer.Reset();
    REQUIRE(mixer.Trigger(HapticCueKind::LightHit, 1.0f));
    const HapticMotorFrame fold_frame = mixer.Step(16.7f);
    CHECK((fold_frame.active && fold_frame.trigger_l_u16 == 0u && fold_frame.trigger_r_u16 == 0u &&
           fold_frame.high_u16 == NormalizeHapticToU16(0.55f + 0.20f * kHapticTriggerFoldGain)));

    // P0 preempts P1, and P3 ambient is ducked during P0/P1 + 100ms buffer.
    mixer.Reset();
    REQUIRE(mixer.Trigger(HapticCueKind::LightHit, 1.0f));
    REQUIRE(mixer.Trigger(HapticCueKind::CritImpact, 1.0f));
    CHECK(mixer.IsAmbientDucked());
    CHECK_FALSE(mixer.Trigger(HapticCueKind::RegenMote, 1.0f));
    const HapticMotorFrame crit_frame = mixer.Step(16.7f);
    CHECK(crit_frame.low_u16 == NormalizeHapticToU16(0.95f));

    // Fatigue governor attenuates sustained high rumble.
    mixer.Reset();
    const f32 initial_fatigue_gain = mixer.FatigueGain();
    for (u32 n = 0u; n < 12u; ++n) {
        (void)mixer.Trigger(HapticCueKind::CritImpact, 1.0f);
        for (u32 step = 0u; step < 10u; ++step) {
            (void)mixer.Step(16.7f);
        }
    }
    CHECK(mixer.FatigueGain() < initial_fatigue_gain);
}

TEST_CASE("frame_graph_test: vfx_validator_all_25_motifs_inspector_and_anomalies") {
    WorldLightingState baseline{};
    baseline.viewport = kDefaultVfxValidationViewport;
    baseline.shadows_enabled = true;
    baseline.shadow_strength = 0.85f;
    baseline.ao_strength = 0.55f;
    baseline.sun_intensity = 1.0f;
    baseline.ambient_color = Vec3{0.40f, 0.42f, 0.46f};
    const f32 base_opacity = SolveCharacterShadow(Vec2{160.0f, 120.0f}, 14.0f, 28.0f, baseline).cast_opacity;
    REQUIRE(base_opacity > 0.1f);

    // Validate all 25 combat motifs cleanly with zero anomalies.
    std::vector<VfxCatalogEntry> catalog;
    catalog.reserve(kCombatMotifCount);
    for (usize i = 0u; i < kCombatMotifCount; ++i) {
        const auto motif = static_cast<CombatMotifId>(i);
        VfxCatalogEntry entry{
            .id = static_cast<u32>(100u + i),
            .name = Str{CombatMotifName(motif)},
            .category = "combat",
            .motif = motif,
            .non_luminous = (motif == CombatMotifId::VenomCloud),
            .expected_max_duration_sec = 2.5f,
            .max_actor_spill_cap = kMaxActorSpillCap,
        };
        const VfxValidationReport report = ValidateVfxEffectRun(entry, baseline);
        CHECK((report.passed && report.anomalies.empty() && report.peak_particles > 0u &&
               report.surviving_particles_post_expiry == 0u &&
               report.min_world_shadow_opacity >= base_opacity - 1.0e-4f));
        catalog.push_back(std::move(entry));
    }

    // Strict non-luminous TransformShift validation.
    const VfxValidationReport nl_shift = ValidateVfxEffectRun(
        VfxCatalogEntry{
            .id = 900u,
            .name = "non_luminous_shift",
            .category = "transform",
            .motif = CombatMotifId::TransformShift,
            .non_luminous = true,
            .expected_max_duration_sec = 2.5f,
            .max_actor_spill_cap = 0.25f,
        },
        baseline);
    CHECK((nl_shift.passed && nl_shift.anomalies.empty() && nl_shift.peak_particles > 0u));

    // VfxInspectorSession selection, play/pause, looping, and deterministic scrub.
    VfxInspectorSession session{};
    session.RegisterCatalog(catalog);
    CHECK_FALSE(session.SelectedIndex().has_value());
    CHECK_FALSE(session.SelectByIndex(999u));
    CHECK_FALSE(session.SelectById(9999u));
    REQUIRE(session.SelectById(105u));
    CHECK((session.SelectedIndex() == Opt<usize>{5u} && session.SelectedEntry() != nullptr &&
           session.SelectedEntry()->motif == CombatMotifId::FireBurst));

    VisualFxSystem fx{};
    WeatherParticlePool pool{};
    const VisualViewportCoord anchor = fx.MapScreen(160.0f, 120.0f);
    session.SetPlaying(true);
    session.SetLooping(true);
    session.StepPreview(0.05f, anchor, fx, pool);
    CHECK((session.CurrentTimeSec() == doctest::Approx(0.05f) && pool.ActiveCount() > 0u));

    session.SetPlaying(false);
    session.ScrubTo(0.10f);
    session.StepPreview(0.50f, anchor, fx, pool);
    CHECK(session.CurrentTimeSec() == doctest::Approx(0.10f));

    // Negative anomaly detection: StrayFloatingRing, ClippedFade, ErasedWorldShadow.
    CHECK_FALSE(CheckGroundRingAnomaly(Vec2{160.0f, 120.0f}, Vec2{162.0f, 121.0f}, 0.50f, 0.50f, 12.0f).has_value());
    const auto stray_offset = CheckGroundRingAnomaly(Vec2{200.0f, 120.0f}, Vec2{160.0f, 120.0f}, 0.50f, 0.50f, 12.0f);
    REQUIRE(stray_offset.has_value());
    CHECK(stray_offset->kind == VfxAnomalyKind::StrayFloatingRing);
    const auto stray_depth = CheckGroundRingAnomaly(Vec2{160.0f, 120.0f}, Vec2{160.0f, 120.0f}, -0.25f, 0.50f, 12.0f);
    REQUIRE(stray_depth.has_value());
    CHECK(stray_depth->kind == VfxAnomalyKind::StrayFloatingRing);

    const VfxValidationReport bad_spill = ValidateVfxEffectRun(
        VfxCatalogEntry{
            .id = 901u,
            .name = "excessive_spill",
            .category = "combat",
            .motif = CombatMotifId::FireBurst,
            .max_actor_spill_cap = 0.60f,
        },
        baseline);
    CHECK_FALSE(bad_spill.passed);
    REQUIRE_FALSE(bad_spill.anomalies.empty());
    CHECK(bad_spill.anomalies.front().kind == VfxAnomalyKind::ClippedFade);

    WorldLightingState erased = baseline;
    erased.shadow_strength = 0.20f;
    const auto shadow_err = CheckWorldShadowAnomaly(baseline, erased, Vec2{160.0f, 120.0f}, 0.25f);
    REQUIRE(shadow_err.has_value());
    CHECK(shadow_err->kind == VfxAnomalyKind::ErasedWorldShadow);

    // Alive World sovereign secondary-accent cues (all 14 battle & field cues bounded).
    for (u8 c = 0u; c <= static_cast<u8>(AliveWorldCue::FieldDoorOpen); ++c) {
        const auto desc = MakeAliveWorldCue(static_cast<AliveWorldCue>(c), Vec2{160.0f, 120.0f}, 0.5f);
        CHECK((desc.custom_impulse_peak <= 0.35f && desc.custom_impulse_radius <= 48.0f &&
               desc.wave.intensity <= 0.14f && desc.wave.radius <= 48.0f));
    }

    // Modern Subtle Wind Particles: breeze/gust wisp alphas, indoor attenuation, vanilla bypass, reduced motion still.
    const auto breeze = ResolveWindWispParams(0.25f, false, false, false);
    const auto gust = ResolveWindWispParams(1.0f, false, false, false);
    const auto indoor = ResolveWindWispParams(0.5f, true, false, false);
    const auto vanilla = ResolveWindWispParams(1.0f, false, true, false);
    const auto reduced = ResolveWindWispParams(1.0f, false, false, true);
    CHECK((breeze.active && breeze.wisp_alpha >= 0.07f && breeze.wisp_alpha <= 0.15f && breeze.mote_alpha >= 0.06f &&
           breeze.mote_alpha <= 0.14f));
    CHECK((gust.wisp_alpha >= 0.14f && gust.wisp_alpha <= 0.24f && indoor.wisp_alpha < breeze.wisp_alpha));
    CHECK((!vanilla.active && vanilla.wisp_alpha == 0.0f && reduced.flow_speed == 0.0f));

    // Live WindWisp spawning via WeatherParticlePool::StepSpawner (outdoor, indoor, reduced_motion, vanilla, >1024).
    WeatherParticlePool wpool{};
    wpool.Seed(77u);
    WeatherConfig wcfg{};
    wcfg.gust_strength = 0.8f;
    wpool.Step(0.5f, wcfg);
    REQUIRE(wpool.ActiveCount() > 0u);
    std::vector<WeatherParticleVertex> wverts(wpool.ActiveCount() * kVerticesPerWeatherParticle);
    const usize wwritten = wpool.FillParticleVertices(wverts, 320.0f, 240.0f);
    REQUIRE(wwritten > 0u);
    bool saw_wind_wisp = false;
    f32 outdoor_peak_alpha = 0.0f;
    for (usize i = 0u; i < wwritten; i += kVerticesPerWeatherParticle) {
        if (static_cast<u32>(std::floor(wverts[i].kind)) == static_cast<u32>(ParticleKind::WindWisp)) {
            saw_wind_wisp = true;
            outdoor_peak_alpha = std::max(outdoor_peak_alpha, wverts[i].a);
        }
    }
    CHECK(saw_wind_wisp);

    // Indoor attenuation lowers wisp alpha; reduced_motion spawns stationary wisps; Vanilla spawns 0.
    wpool.Clear();
    wpool.Seed(77u);
    WeatherConfig indoor_cfg = wcfg;
    indoor_cfg.indoor_or_menu = true;
    wpool.Step(0.5f, indoor_cfg);
    std::vector<WeatherParticleVertex> iverts(wpool.ActiveCount() * kVerticesPerWeatherParticle);
    const usize iwritten = wpool.FillParticleVertices(iverts, 320.0f, 240.0f);
    f32 indoor_peak_alpha = 0.0f;
    for (usize i = 0u; i < iwritten; i += kVerticesPerWeatherParticle) {
        if (static_cast<u32>(std::floor(iverts[i].kind)) == static_cast<u32>(ParticleKind::WindWisp)) {
            indoor_peak_alpha = std::max(indoor_peak_alpha, iverts[i].a);
        }
    }
    CHECK(indoor_peak_alpha < outdoor_peak_alpha);

    wpool.Clear();
    wpool.Seed(77u);
    WeatherConfig reduced_cfg = wcfg;
    reduced_cfg.reduced_motion = true;
    wpool.Step(0.3f, reduced_cfg);
    REQUIRE(wpool.ActiveCount() > 0u);
    std::vector<WeatherParticleVertex> rverts0(wpool.ActiveCount() * kVerticesPerWeatherParticle);
    const usize rw0 = wpool.FillParticleVertices(rverts0, 320.0f, 240.0f);
    const f32 rx0 = rw0 > 0u ? rverts0[0].x : 0.0f;
    wpool.Step(0.05f, WeatherConfig{});
    std::vector<WeatherParticleVertex> rverts1(wpool.ActiveCount() * kVerticesPerWeatherParticle);
    const usize rw1 = wpool.FillParticleVertices(rverts1, 320.0f, 240.0f);
    if (rw0 > 0u && rw1 > 0u) CHECK(rverts1[0].x == doctest::Approx(rx0));

    wpool.SetVanillaDisabled(true);
    wpool.Step(0.5f, wcfg);
    CHECK(wpool.ActiveCount() == 0u);

    // Dynamic particle growth past 1024 particles (zero fixed array cap).
    wpool.SetVanillaDisabled(false);
    wpool.Clear();
    CHECK(wpool.Emit(ParticleEmitParams{.kind = ParticleKind::WindWisp, .count = 1500u, .life_sec = 2.0f}) == 1500u);
    CHECK(wpool.ActiveCount() == 1500u);
}

} // namespace
