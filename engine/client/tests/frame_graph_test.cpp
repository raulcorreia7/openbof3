#include <engine/client/editor/platform.hpp>
#include <engine/client/render/frame_graph.hpp>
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
    std::array<CombatAuraCandidate, kMaxActiveCombatAuras> out{};
    const usize selected = SelectTopCombatAuras(candidates, out);
    REQUIRE(selected == kMaxActiveCombatAuras);
    CHECK((out[0].actor_index == 3u && out[1].actor_index == 1u && out[2].actor_index == 2u));
    CHECK((out[3].actor_index == 5u && out[4].actor_index == 6u && out[5].actor_index == 7u));

    const std::array<CombatAuraCandidate, 6u> party_heavy = {{
        make_cand(1u, 0u, 5, false, false),
        make_cand(2u, 0u, 4, false, false),
        make_cand(3u, 0u, 3, false, false),
        make_cand(4u, 0u, 2, false, false),
        make_cand(5u, 0u, 1, false, false),
        make_cand(20u, 1u, 2, false, false),
    }};
    const usize backfill_selected = SelectTopCombatAuras(party_heavy, out);
    REQUIRE(backfill_selected == kMaxActiveCombatAuras);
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

} // namespace
