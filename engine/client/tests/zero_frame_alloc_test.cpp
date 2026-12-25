#include <engine/client/audio.hpp>
#include <engine/client/error_assets.hpp>
#include <engine/client/frame_graph.hpp>
#include <engine/client/hd2d_post.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/client/pixel_aa.hpp>
#include <engine/client/sprite_shadow.hpp>
#include <engine/client/ui_backend.hpp>
#include <engine/client/ui_document.hpp>
#include <engine/client/ui_markdown.hpp>
#include <engine/client/ui_texture_bank.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/world.hpp>

#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <iostream>

namespace {

using namespace client;
using namespace core;
using namespace rhi;
using namespace sim;
using namespace core::literals;

TEST_CASE("zero_frame_alloc_test: run_zero_frame_allocations_test") {
    SimWorld world;
    auto& reg = world.Registry();

    for (u32 i = 0; i < 256; ++i) {
        const entt::entity e = reg.create();
        reg.emplace<Transform>(e, Transform{Vec3{static_cast<f32>(i), 0.0f, 0.0f}});
        reg.emplace<WorldTransform>(e);
    }

    world.Scheduler().RegisterSystem(SimPhase::Sim, "move_entities"_id, [](entt::registry& r, f64 dt) {
        auto view = r.view<Transform>();
        const f32 step = static_cast<f32>(dt);
        for (const entt::entity e : view) {
            view.get<Transform>(e).position.x += step;
        }
    });

    FrameArena frame_arena{usize{4} * 1024 * 1024, usize{64} * 1024};
    Device device;
    const PipelineHandle pso = device.CreatePipeline(PipelineDesc{"steady"_id, 0xABCDu, "steady"});

    FrameGraph fg;
    Hd2dSceneSubmission scene{};
    scene.terrain_meshes.push_back(MeshInstance{Mat4{1.0f}, 600u, pso});
    scene.billboard_sprites.push_back(SpriteInstance{Vec3{1.0f, 0.0f, 2.0f}, Vec2{1.0f, 1.0f}, 2.0f, 0u});
    scene.sprite_pipeline = pso;
    scene.agx_pipeline = pso;

    // Warmup frames (commit both ping-pong FrameArena buffers + pre-grow FrameGraph & RHI pools)
    CapturePrevTransforms(reg);
    for (int w = 0; w < 4; ++w) {
        frame_arena.swap(false);
        auto* scratch = frame_arena.Current().Alloc<Vec4>(128);
        REQUIRE_MESSAGE(scratch != nullptr, "warmup FrameArena alloc failed");
        CapturePrevTransforms(reg);
        world.Tick(1.0 / 60.0);
        const auto presented = PresentInterpolated(reg, 0.5, frame_arena.Current(), false);
        REQUIRE_MESSAGE(presented.size() == 256u, "warmup PresentInterpolated count mismatch");
        fg.BindFrameArena(frame_arena);
        fg.Reset();
        BuildHd2dPipeline(fg, scene);
        (void)fg.Compile();
        const FrameStats st = fg.Execute(device);
        REQUIRE_MESSAGE(st.pass_count == 3u, "warmup FrameGraph pass count mismatch");
    }

    // Measure 120 steady-state frames: MUST incur ZERO heap allocations (including per-frame FrameGraph rebuild +
    // PresentInterpolated into FrameArena MutSpan)!
    fixtures::AllocationCounter steady_counter;

    u64 acc_hash = 0;
    for (int frame = 0; frame < 120; ++frame) {
        frame_arena.swap(false);
        auto* per_frame = frame_arena.Current().Alloc<Vec4>(128);
        per_frame[0] = Vec4{static_cast<f32>(frame), 1.0f, 2.0f, 3.0f};
        CapturePrevTransforms(reg);
        world.Tick(1.0 / 60.0);
        const auto presented = PresentInterpolated(reg, 0.5, frame_arena.Current(), false);
        REQUIRE_MESSAGE(presented.size() == 256u, "steady PresentInterpolated count mismatch");
        fg.BindFrameArena(frame_arena);
        fg.Reset();
        BuildHd2dPipeline(fg, scene);
        (void)fg.Compile();
        const FrameStats st = fg.Execute(device);
        acc_hash ^= st.frame_hash;
    }

    const u64 steady_allocs = steady_counter.Finish();

    std::cout << "ZeroFrameAllocations: 120 steady-state frames, heap_allocs=" << steady_allocs << ", hash=" << acc_hash
              << "\n";
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady-state frame performed unexpected heap allocations!");

    device.DestroyPipeline(pso);
}

TEST_CASE("zero_frame_alloc_test: steady_ui_markdown_texture_and_document_zero_allocs") {
    UITextureBank textures;
    const auto sprite_h =
        textures.RegisterSlot("panel_frame", 1u, 32u, 32u, UIUVRect{}, UINineSliceBorders{4.0f, 4.0f, 4.0f, 4.0f});
    REQUIRE(sprite_h.has_value());

    UIDataStore store;
    CHECK(store.Set("player.hp", i64{80}));
    CHECK(store.Set("player.name", Str{"Runner"}));
    CHECK(store.Set("show_banner", true));

    constexpr StrView kToml = R"(
schema = 1

[root]
id = "hud"
kind = "container"
direction = "column"

[[root.children]]
id = "bg"
kind = "panel"
height = 40.0
color = "#102030CC"

[[root.children]]
id = "banner"
kind = "sprite"
height = 40.0
sprite = "panel_frame"
visible_if = "show_banner"

[[root.children]]
id = "notes"
kind = "markdown"
flex_grow = 1.0
text = "# ${player.name}\n\n```txt\nsteady\n```"
)";

    const auto doc = ParseUiDocumentToml(kToml);
    REQUIRE(doc.has_value());
    const UIResolvedTree tree = BuildUiTree(*doc, store, 640.0f, 360.0f);

    UIMarkdownLayoutCache md_cache_tree;
    UIMarkdownLayoutCache md_cache;
    FrameArena frame_arena{usize{1} * 1024u * 1024u, usize{64} * 1024u};
    const UISpriteSpec* spec = textures.GetByName("panel_frame");
    REQUIRE(spec != nullptr);
    constexpr StrView kCachedMd = "# Cached\n\n```txt\nbody\n```";

    // Warm up both FrameArena pages and populate both markdown layout caches.
    for (int w = 0; w < 2; ++w) {
        frame_arena.swap(false);
        ArenaUIDrawList draw_list(frame_arena.Current());
        (void)EmitUiTreeQuads(draw_list, tree, textures, md_cache_tree, 10u);
        (void)EmitSpriteQuads(draw_list, *spec, UIRect{0.0f, 0.0f, 64.0f, 48.0f}, Vec4{1.0f}, 20u);
        const MarkdownLayout& md = md_cache.GetOrBuild(kCachedMd, 320.0f);
        (void)RenderMarkdownToDrawList(draw_list, md, UIRect{0.0f, 0.0f, 320.0f, 200.0f}, 30u);
    }
    const u64 builds_after_warmup = md_cache.RebuildCount();
    CHECK(md_cache_tree.RebuildCount() == 1u);
    CHECK(builds_after_warmup == 1u);

    fixtures::AllocationCounter steady_counter;
    usize emitted_total = 0u;
    i64 hp_sum = 0;
    for (int frame = 0; frame < 120; ++frame) {
        frame_arena.swap(false);
        ArenaUIDrawList draw_list(frame_arena.Current());
        hp_sum += store.GetInt("player.hp").value_or(0);
        const auto name = store.GetString("player.name");
        REQUIRE(name.has_value());
        emitted_total += EmitUiTreeQuads(draw_list, tree, textures, md_cache_tree, 10u);
        emitted_total += EmitSpriteQuads(draw_list, *spec, UIRect{0.0f, 0.0f, 64.0f, 48.0f}, Vec4{1.0f}, 20u);
        const MarkdownLayout& md = md_cache.GetOrBuild(kCachedMd, 320.0f);
        emitted_total += RenderMarkdownToDrawList(draw_list, md, UIRect{0.0f, 0.0f, 320.0f, 200.0f}, 30u);
    }
    const u64 steady_allocs = steady_counter.Finish();

    CHECK(hp_sum == 120 * 80);
    CHECK(emitted_total > 0u);
    CHECK(md_cache_tree.RebuildCount() == 1u);
    CHECK(md_cache.RebuildCount() == builds_after_warmup);
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady-state UI/markdown/texture/data-store loop allocated on heap!");
}

TEST_CASE("zero_frame_alloc_test: error_assets and hd2d client modules incur zero steady-state allocs") {
    ErrorAssets errors{120u};
    u64 warnings_seen = 0u;
    errors.SetWarningCallback([&warnings_seen](const MissingAssetWarning&) { ++warnings_seen; });
    const PixelAaConfig aa_cfg{PixelAaMode::SubpixelSharp, 1.25f, 1.0f, 0.0f, true};
    const Hd2dPostConfig post_cfg = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    const SpriteShadowCasterDesc caster{{1.0f, 0.0f, 2.0f}, 0.0f, 1.0f, 2.0f};
    const SpriteShadowLightDesc light{{0.35f, 0.85f, 0.40f}, 4.0f, 0.20f, 0.65f};

    // Warmup call registers the warning path entry in inline storage.
    (void)errors.ReportMissingOrCorrupt("sprites/missing_unit.png", MissingAssetReason::Missing, 0u);
    CHECK(warnings_seen == 1u);

    fixtures::AllocationCounter counter;
    f32 acc = 0.0f;
    usize pass_total = 0u;
    for (u64 frame = 1u; frame <= 120u; ++frame) {
        (void)errors.ReportMissingOrCorrupt("sprites/missing_unit.png", MissingAssetReason::Missing, frame);
        const PixelAaKernelParams aa = ComputePixelAaParams(aa_cfg, 320.0f, 800.0f);
        acc += SamplePixelAaCoord(0.37f, 320.0f, aa);
        const Hd2dPassPlan plan = PlanHd2dPasses(post_cfg, 1920u, 1080u);
        pass_total += plan.passes.size();
        const SpriteShadowResult shadows = ComputeSpriteShadows(SpriteShadowKind::Combined, caster, light);
        acc += shadows.contact.opacity + shadows.directional.opacity;
    }
    const u64 steady_allocs = counter.Finish();

    CHECK(acc > 0.0f);
    CHECK(pass_total == 120u * 6u);
    CHECK(errors.SuppressedCount() == 119u);
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady-state ErrorAssets/HD-2D helper loop allocated on heap!");
}

TEST_CASE("zero_frame_alloc_test: FDN StudioHd reverb and RmlUi DataModelHandle theme hot-swap incur zero allocs") {
    // 1. 8x8 Hadamard FDN StudioHd reverb: zero RT-thread allocations across 120 blocks + live mode toggling.
    AudioClip impulse{};
    impulse.sample_rate = 48000u;
    impulse.channels = 1u;
    impulse.pcm_interleaved.assign(128u, 0.8f);

    SoundWorld sound{48000u, 2u, 32u, 512u};
    CHECK(sound.GetReverbMode() == ReverbMode::Bypass);
    sound.SetReverbMode(ReverbMode::StudioHd);
    CHECK(sound.GetReverbMode() == ReverbMode::StudioHd);
    REQUIRE(sound.PlayClip(&impulse, Vec3{0.0f}, 1.0f, false));
    std::vector<f32> audio_buf(256u * 2u, 0.0f);
    // Warm up one block.
    sound.RenderAudioFrames(audio_buf.data(), 256u, 2u);

    fixtures::AllocationCounter audio_counter;
    f32 fdn_energy = 0.0f;
    for (u32 b = 0u; b < 120u; ++b) {
        if (b == 80u) sound.SetReverbMode(ReverbMode::Bypass);
        sound.RenderAudioFrames(audio_buf.data(), 256u, 2u);
        for (const f32 s : audio_buf) fdn_energy += std::abs(s);
    }
    const u64 audio_allocs = audio_counter.Finish();
    CHECK(fdn_energy > 1.0f);
    REQUIRE_MESSAGE(audio_allocs == 0u, "FDN StudioHd reverb performed heap allocations!");

    // 2. RmlUi 6 DataModelHandle live theme-pack hot-swap: zero heap churn across 120 frames.
    RmlUiBackend rml;
    REQUIRE(rml.ThemeModelHandle().Valid());
    constexpr StrView kThemeRml =
        "<rml><body><panel style=\"width:320px;height:80px;background-color:#203040\">HUD</panel></body></rml>";
    REQUIRE(rml.MountDocument("theme.hud"_id, kThemeRml));
    (void)rml.PushNotification(
        NotificationRequest{.severity = NotificationSeverity::Info, .title = "Theme", .ttl_sec = 60.0f});

    FrameArena ui_arena{usize{1} * 1024u * 1024u, usize{64} * 1024u};
    // Warm up both FrameArena pages and initial document tree build.
    for (int w = 0; w < 2; ++w) {
        ui_arena.swap(false);
        ArenaUIDrawList draw_list(ui_arena.Current(), 64u);
        (void)rml.Render(UIRenderTarget{1280.0f, 720.0f, 1.0f, &draw_list});
    }

    const UIThemeSpec theme_a{
        .id = "dawn"_id,
        .surface_rgba = Vec4{0.10f, 0.12f, 0.18f, 0.92f},
        .accent_rgba = Vec4{0.92f, 0.62f, 0.20f, 1.0f},
        .text_rgba = Vec4{0.98f, 0.97f, 0.94f, 1.0f},
        .scale = 1.0f,
    };
    const UIThemeSpec theme_b{
        .id = "dusk"_id,
        .surface_rgba = Vec4{0.06f, 0.08f, 0.14f, 0.95f},
        .accent_rgba = Vec4{0.30f, 0.75f, 0.95f, 1.0f},
        .text_rgba = Vec4{0.92f, 0.96f, 1.0f, 1.0f},
        .scale = 1.25f,
    };

    const u64 dirty_before = rml.ThemeDirtyCount();
    fixtures::AllocationCounter ui_counter;
    usize quads_total = 0u;
    for (u32 f = 0u; f < 120u; ++f) {
        ui_arena.swap(false);
        ArenaUIDrawList draw_list(ui_arena.Current(), 64u);
        REQUIRE(rml.HotSwapThemePack((f & 1u) == 0u ? theme_a : theme_b));
        quads_total += rml.Render(UIRenderTarget{1280.0f, 720.0f, 1.0f, &draw_list});
    }
    const u64 ui_allocs = ui_counter.Finish();
    CHECK(quads_total > 0u);
    CHECK(rml.ThemeDirtyCount() == dirty_before + 120u);
    CHECK(rml.ThemeBindings().theme_id == "dusk"_id);
    REQUIRE_MESSAGE(ui_allocs == 0u, "RmlUi DataModelHandle live theme hot-swap allocated on heap!");
}

} // namespace
