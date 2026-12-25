#include <engine/client/anim_graph.hpp>
#include <engine/client/draw_batcher.hpp>
#include <engine/client/facial_anim.hpp>
#include <engine/client/feedback_world.hpp>
#include <engine/client/material_maps.hpp>
#include <engine/client/nextgen_pipeline.hpp>
#include <engine/client/skeletal_rig.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <vector>

namespace {

using namespace client;
using namespace core;
using namespace core::literals;

[[nodiscard]] rhi::DeviceCapabilities MakeCapsForTier(rhi::FeatureTier tier) noexcept {
    rhi::DeviceCapabilities caps{};
    caps.supports_anisotropy = tier != rhi::FeatureTier::Basic;
    caps.supports_indirect_draw_first_instance = tier == rhi::FeatureTier::High || tier == rhi::FeatureTier::Ultra;
    caps.max_fragment_samplers = tier == rhi::FeatureTier::Ultra ? 16u : 8u;
    switch (tier) {
    case rhi::FeatureTier::Basic:
        caps.is_constrained_backend = true;
        break;
    case rhi::FeatureTier::Standard:
        caps.supports_hdr_float = true;
        break;
    case rhi::FeatureTier::High:
        caps.supports_hdr_float = true;
        caps.supports_compute = true;
        caps.supports_depth_mrt = true;
        break;
    case rhi::FeatureTier::Ultra:
        caps.supports_hdr_float = true;
        caps.supports_compute = true;
        caps.supports_depth_mrt = true;
        caps.supports_msaa_4x = true;
        break;
    }
    return caps;
}

[[nodiscard]] SkeletalAsset MakeAnimatedRigAsset(bool is_rig_2d) {
    SkeletalAsset asset{};
    asset.name = is_rig_2d ? "hero_rig2d" : "hero_mesh3d";
    asset.is_rig_2d = is_rig_2d;
    asset.skeleton.joint_names = {"root", "spine"};
    asset.skeleton.parent_indices = {-1, 0};
    asset.skeleton.rest_pose = {{Vec3{0.0f}, {}, Vec3{1.0f}}, {Vec3{0.0f, 1.0f, 0.0f}, {}, Vec3{1.0f}}};
    asset.inverse_bind_matrices = {Mat4{1.0f}, Mat4{1.0f}};
    anim::AnimClip clip{"walk", 1.0f, {}};
    anim::KeyframeTrack tr{1u,
                           {0.0f, 0.5f, 1.0f},
                           {{Vec3{0.0f, 1.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}},
                            {Vec3{0.0f, 1.5f, 0.25f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}},
                            {Vec3{0.0f, 1.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}}}};
    clip.tracks.push_back(std::move(tr));
    asset.clips.push_back(std::move(clip));
    asset.sockets.push_back({"cape_pin", "cape_pin"_id, 1u, {Vec3{0.0f, 0.1f, -0.2f}, {}, Vec3{1.0f}}});
    return asset;
}

TEST_CASE("nextgen_pipeline: sampler anisotropy and tier-gated shadow selection") {
    const auto basic_caps = MakeCapsForTier(rhi::FeatureTier::Basic);
    const auto ultra_caps = MakeCapsForTier(rhi::FeatureTier::Ultra);

    const rhi::SamplerDesc basic_world = MakeWorldSamplerDesc(basic_caps);
    CHECK_FALSE(basic_world.enable_anisotropy);
    CHECK(basic_world.max_anisotropy == doctest::Approx(1.0f));

    const rhi::SamplerDesc ultra_world = MakeWorldSamplerDesc(ultra_caps);
    CHECK(ultra_world.linear);
    CHECK(ultra_world.enable_anisotropy);
    CHECK(ultra_world.max_anisotropy == doctest::Approx(kDefaultWorldMaxAnisotropy));

    const rhi::SamplerDesc pixel = MakePixelSamplerDesc();
    CHECK_FALSE(pixel.linear);
    CHECK_FALSE(pixel.enable_anisotropy);
    CHECK(pixel.max_anisotropy == doctest::Approx(1.0f));
    struct TierCase {
        rhi::FeatureTier tier;
        ShadowBackendKind expected_shadow;
        bool expect_gi;
        bool expect_aliasing_savings;
    };
    constexpr std::array kCases{
        TierCase{rhi::FeatureTier::Basic, ShadowBackendKind::None, false, false},
        TierCase{rhi::FeatureTier::Standard, ShadowBackendKind::ShadowAtlas, false, true},
        TierCase{rhi::FeatureTier::High, ShadowBackendKind::VirtualShadowMap, true, true},
        TierCase{rhi::FeatureTier::Ultra, ShadowBackendKind::VirtualShadowMap, true, true},
    };
    for (const auto& tc : kCases) {
        NextGenPipeline pipeline;
        NextGenConfig cfg{};
        cfg.caps = MakeCapsForTier(tc.tier);
        cfg.viewport_width = 640u;
        cfg.viewport_height = 360u;
        cfg.post_preset = Hd2dPresetId::Hd2dCinematic;
        pipeline.Configure(cfg);
        CHECK(pipeline.ActiveTier() == tc.tier);
        CHECK(pipeline.ActiveShadowBackend() == tc.expected_shadow);
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
        CHECK(pipeline.GiOutputs().gi_enabled == tc.expect_gi);
        const bool expect_vsm = tc.expected_shadow == ShadowBackendKind::VirtualShadowMap;
        const bool expect_atlas = tc.expected_shadow == ShadowBackendKind::ShadowAtlas;
        CHECK((pipeline.TryVsm() != nullptr && pipeline.TryVsm()->Enabled()) == expect_vsm);
        CHECK(pipeline.GiOutputs().shadow_enabled == expect_atlas);
        if (tc.expect_aliasing_savings) CHECK(pipeline.LastReport().graph_stats.saved_bytes > 0u);
#else
        (void)tc.expect_gi;
        (void)tc.expect_aliasing_savings;
#endif
        const u32 culled_before = pipeline.LastReport().graph_stats.culled_passes;
        const FGResourceHandle unused = pipeline.Graph().CreateTexture(
            rhi::TextureDesc{64u, 64u, 1u, rhi::TextureFormat::RGBA8Unorm, "unused_probe"});
        pipeline.Graph().AddPass("unused_probe_pass", {{unused, FGAccess::Write}}, false, nullptr);
        CHECK(pipeline.CompileFrameGraph().culled_passes == culled_before + 1u);
    }
}

TEST_CASE("nextgen_pipeline: batch merging, material maps, lightmap, and weather sky/cloth coupling") {
    NextGenPipeline pipeline;
    NextGenConfig cfg{};
    cfg.caps = MakeCapsForTier(rhi::FeatureTier::Ultra);
    cfg.weather = WeatherKind::Clear;
    cfg.time_of_day_hours = 12.0f;
    pipeline.Configure(cfg);
    pipeline.ResolveMaterialBundle(nullptr, "", "textures/hero_albedo.png");
    CHECK(pipeline.ActiveMaterials().normal.is_fallback);
    CHECK(pipeline.ActiveMaterials().emissive.is_fallback);
    CHECK(pipeline.ActiveMaterials().orm.is_fallback);
    CHECK(pipeline.ActiveMaterials().roughness.is_fallback);
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    LightmapDesc lm_desc{};
    lm_desc.id = "town_square";
    lm_desc.width = 1u;
    lm_desc.height = 1u;
    auto lm = LightmapSet::FromHdrBuffers(lm_desc, std::vector<Vec3>{Vec3{0.4f, 0.3f, 0.2f}});
    REQUIRE(lm.has_value());
    lm->SetBlendFactor(0.5f);
    pipeline.SetLightmap(std::move(lm));
    const Vec3 clear_noon_irr = pipeline.EvaluateIndirectIrradiance(Vec2{0.5f, 0.5f}, Vec3{0.0f, 1.0f, 0.0f});
    CHECK(clear_noon_irr.y > 0.0f);
    pipeline.Cloth().InitChain(4u, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, -0.2f, 0.0f});
    pipeline.Cloth().AddPin(0u, "cape_pin"_id);
#endif
    pipeline.BeginDrawBatch();
    DrawPacket pkt{};
    pkt.key = {1u, 1u, 1u, 0u};
    pkt.index_count = 6u;
    pkt.indexed = true;
    REQUIRE(pipeline.SubmitDrawPacket(pkt));
    REQUIRE(pipeline.SubmitDrawPacket(pkt));
    pkt.key.material_id = 2u;
    REQUIRE(pipeline.SubmitDrawPacket(pkt));

    NextGenFrameInputs inputs{};
    inputs.dt_sec = 1.0f / 60.0f;
    inputs.weather = WeatherKind::Fog;
    inputs.time_of_day_hours = 23.0f;
    pipeline.StepFrame(inputs);
    const auto& report = pipeline.LastReport();
    CHECK(report.batch_stats.submitted_packets == 3u);
    CHECK(report.batch_stats.batch_count == 2u);
    CHECK(report.batch_stats.merged_packet_count == 1u);
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    const Vec3 foggy_night_irr = pipeline.EvaluateIndirectIrradiance(Vec2{0.5f, 0.5f}, Vec3{0.0f, 1.0f, 0.0f});
    CHECK(math::Length(clear_noon_irr - foggy_night_irr) > 0.01f);
    // Switch to windy rain and confirm weather wind moves the free cloth tail.
    const Vec3 before_tail = pipeline.Cloth().Positions().back();
    inputs.weather = WeatherKind::Rain;
    for (int i = 0; i < 12; ++i) pipeline.StepFrame(inputs);
    CHECK(math::Length(pipeline.LastReport().weather_wind) > 0.0f);
    CHECK(math::Distance(pipeline.Cloth().Positions().back(), before_tail) > 1e-4f);
#endif
}

TEST_CASE("nextgen_pipeline: combat hit feel, animation socket cloth pin, facial rig, and zero steady-state allocs") {
    NextGenPipeline pipeline;
    NextGenConfig cfg{};
    cfg.caps = MakeCapsForTier(rhi::FeatureTier::High);
    cfg.viewport_width = 320u;
    cfg.viewport_height = 180u;
    pipeline.Configure(cfg);
    u32 rumble_calls = 0u;
    f32 peak_rumble = 0.0f;
    pipeline.SetRumbleCallback([&](const NextGenRumbleEvent& evt) {
        ++rumble_calls;
        peak_rumble = std::max(peak_rumble, evt.low_frequency);
    });
    FeedbackCueDef adsr_cue{};
    adsr_cue.low_freq = 0.9f;
    adsr_cue.high_freq = 0.6f;
    adsr_cue.duration_sec = 0.2f;
    adsr_cue.cooldown_sec = 0.0f;
    adsr_cue.attack_sec = 0.02f;
    adsr_cue.sustain_sec = 0.08f;
    adsr_cue.decay_sec = 0.1f;
    adsr_cue.sustain_level = 0.8f;
    REQUIRE(pipeline.Feedback().RegisterCue("combat_adsr"_id, adsr_cue));
    SkeletalAsset mesh_asset = MakeAnimatedRigAsset(false);
    SkeletalAsset rig2d_asset = MakeAnimatedRigAsset(true);
    const anim::SkeletonDesc skel = mesh_asset.skeleton;
    REQUIRE(pipeline.RegisterSkeletalAsset("hero_3d"_id, std::move(mesh_asset), false));
    REQUIRE(pipeline.RegisterSkeletalAsset("hero_2d"_id, std::move(rig2d_asset), true));
    SkeletalAsset graph_clip_owner = MakeAnimatedRigAsset(false);
    AnimState walk_state{};
    walk_state.id = "walk"_id;
    walk_state.kind = AnimNodeKind::Clip;
    walk_state.clip = graph_clip_owner.clips.data();
    walk_state.looping = true;
    pipeline.Animation().AddState(std::move(walk_state));
    REQUIRE(pipeline.Animation().SetInitialState("walk"_id));
    pipeline.Animation().Prepare(skel);
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    pipeline.Cloth().InitChain(3u, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, -0.2f, 0.0f});
    pipeline.Cloth().AddPin(0u, "cape_pin"_id);
#endif
    pipeline.Facial().FeedDialogueSyllable(U'a', 0.2f);
    pipeline.Facial().TriggerBlink();
    NextGenCombatHitEvent hit{};
    hit.custom_haptic_cue = "combat_adsr"_id;
    hit.trauma = 0.8f;
    hit.spark_burst_count = 32u;
    pipeline.TriggerCombatHit(hit);

    NextGenFrameInputs inputs{};
    inputs.dt_sec = 1.0f / 60.0f;
    inputs.weather = WeatherKind::Rain;
    inputs.screen_shake_scale = 1.0f;
    inputs.anim_skeleton = &skel;
    inputs.active_visual_asset = "hero_3d"_id;
    inputs.active_cloth_socket = "cape_pin"_id;

    f32 max_shake = 0.0f;
    for (int i = 0; i < 6; ++i) {
        pipeline.StepFrame(inputs);
        max_shake = std::max(max_shake, pipeline.LastReport().shake.effective_shake);
    }
    CHECK(max_shake > 0.0f);
    CHECK(rumble_calls > 0u);
    CHECK(peak_rumble > 0.0f);
    CHECK(pipeline.LastReport().live_gpu_particles > 0u);
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    CHECK(pipeline.LastReport().peak_fire_luminance > 0.0f);
    CHECK(pipeline.LastReport().peak_water_height > 0.0f);
    CHECK(pipeline.LastReport().cloth_socket_anchored);
#endif
    CHECK(pipeline.LastReport().facial.mouth_open > 0.0f);

    // Accessibility scale 0 zeroes camera shake cleanly.
    inputs.screen_shake_scale = 0.0f;
    pipeline.StepFrame(inputs);
    CHECK(pipeline.LastReport().shake.effective_shake == doctest::Approx(0.0f));

    // Steady-state zero-allocation check (both StepFrame and ExecuteFrameGraph).
    rhi::Device device;
    for (int w = 0; w < 3; ++w) {
        pipeline.StepFrame(inputs);
        (void)pipeline.ExecuteFrameGraph(device);
    }
    fixtures::AllocationCounter step_allocs;
    for (int f = 0; f < 60; ++f) pipeline.StepFrame(inputs);
    CHECK(step_allocs.Finish() == 0u);
    fixtures::AllocationCounter graph_allocs;
    for (int f = 0; f < 60; ++f) (void)pipeline.ExecuteFrameGraph(device);
    CHECK(graph_allocs.Finish() == 0u);
}

TEST_CASE("nextgen_pipeline: pay-only-for-what-you-use subsystem lifecycle") {
    NextGenPipeline pipeline;
    NextGenConfig cfg{};
    cfg.caps = MakeCapsForTier(rhi::FeatureTier::Ultra);
    cfg.subsystem_mask = kNextGenSubsystemsNone;
    pipeline.Configure(cfg);

    // (a) kNone: zero bytes, zero optional ticks, zero FrameGraph passes.
    CHECK(pipeline.ActiveSubsystemBytes() == 0u);
    CHECK(pipeline.LastReport().graph_stats.total_passes == 0u);
    CHECK((!pipeline.TryBatcher() && !pipeline.TryFacial()));
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    CHECK((!pipeline.TryVsm() && !pipeline.TryWater() && !pipeline.TrySmokeFire() && !pipeline.TryCloth()));
#endif
    NextGenFrameInputs inputs{};
    inputs.dt_sec = 1.0f / 60.0f;
    rhi::Device device;
    pipeline.StepFrame(inputs);
    CHECK(pipeline.LastReport().optional_ticks == 0u);
    CHECK(pipeline.ExecuteFrameGraph(device).pass_count == 0u);
    // (b) Selective enable leaves all other subsystems null / 0 ticks.
    pipeline.EnableSubsystem(NextGenSubsystem::Facial);
    const usize facial_bytes = pipeline.ActiveSubsystemBytes();
    CHECK(facial_bytes > 0u);
    CHECK((pipeline.TryFacial() && !pipeline.TryBatcher() && !pipeline.TryGpuParticles()));
    pipeline.StepFrame(inputs);
    CHECK(pipeline.LastReport().optional_ticks == 1u);
    // (c) Disable frees the subsystem and lowers ActiveSubsystemBytes().
    pipeline.EnableSubsystem(NextGenSubsystem::CameraShake);
    CHECK(pipeline.ActiveSubsystemBytes() > facial_bytes);
    pipeline.DisableSubsystem(NextGenSubsystem::CameraShake);
    CHECK(!pipeline.TryShake());
    CHECK(pipeline.ActiveSubsystemBytes() == facial_bytes);
    pipeline.DisableSubsystem(NextGenSubsystem::Facial);
    CHECK(pipeline.ActiveSubsystemBytes() == 0u);
}

} // namespace
