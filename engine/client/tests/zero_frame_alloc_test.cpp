#include <engine/client/frame_graph.hpp>
#include <engine/client/ui_document.hpp>
#include <engine/client/ui_markdown.hpp>
#include <engine/client/ui_texture_bank.hpp>
#include <engine/core/arena.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/world.hpp>

#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <iostream>

namespace {

using namespace engine::client;
using namespace engine::core;
using namespace engine::rhi;
using namespace engine::sim;
using namespace engine::core::literals;

TEST_CASE("zero_frame_alloc_test: run_zero_frame_allocations_test") {
    SimWorld world;
    auto& reg = world.registry();

    for (u32 i = 0; i < 256; ++i) {
        const entt::entity e = reg.create();
        reg.emplace<Transform>(e, Transform{Vec3{static_cast<f32>(i), 0.0f, 0.0f}});
        reg.emplace<WorldTransform>(e);
    }

    world.scheduler().register_system(SimPhase::Sim, "move_entities"_id, [](entt::registry& r, f64 dt) {
        auto view = r.view<Transform>();
        const f32 step = static_cast<f32>(dt);
        for (const entt::entity e : view) {
            view.get<Transform>(e).position.x += step;
        }
    });

    FrameArena frame_arena{usize{4} * 1024 * 1024, usize{64} * 1024};
    Device device;
    const PipelineHandle pso = device.create_pipeline(PipelineDesc{"steady"_id, 0xABCDu, "steady"});

    FrameGraph fg;
    Hd2dSceneSubmission scene{};
    scene.terrain_meshes.push_back(MeshInstance{Mat4{1.0f}, 600u, pso});
    scene.billboard_sprites.push_back(SpriteInstance{Vec3{1.0f, 0.0f, 2.0f}, Vec2{1.0f, 1.0f}, 2.0f, 0u});
    scene.sprite_pipeline = pso;
    scene.agx_pipeline = pso;
    build_hd2d_pipeline(fg, scene);
    (void)fg.compile();

    // Warmup frames (commit both ping-pong FrameArena buffers + pre-grow RHI pools)
    for (int w = 0; w < 4; ++w) {
        frame_arena.swap(false);
        auto* scratch = frame_arena.current().alloc<Vec4>(128);
        REQUIRE_MESSAGE(scratch != nullptr, "warmup FrameArena alloc failed");
        world.tick(1.0 / 60.0);
        const FrameStats st = fg.execute(device);
        REQUIRE_MESSAGE(st.pass_count == 3u, "warmup FrameGraph pass count mismatch");
    }

    // Measure 120 steady-state frames: MUST incur ZERO heap allocations!
    fixtures::AllocationCounter steady_counter;

    u64 acc_hash = 0;
    for (int frame = 0; frame < 120; ++frame) {
        frame_arena.swap(false);
        auto* per_frame = frame_arena.current().alloc<Vec4>(128);
        per_frame[0] = Vec4{static_cast<f32>(frame), 1.0f, 2.0f, 3.0f};
        world.tick(1.0 / 60.0);
        const FrameStats st = fg.execute(device);
        acc_hash ^= st.frame_hash;
    }

    const u64 steady_allocs = steady_counter.finish();

    std::cout << "ZeroFrameAllocations: 120 steady-state frames, heap_allocs=" << steady_allocs << ", hash=" << acc_hash
              << "\n";
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady-state frame performed unexpected heap allocations!");

    device.destroy_pipeline(pso);
}

TEST_CASE("zero_frame_alloc_test: steady_ui_markdown_texture_and_document_zero_allocs") {
    UiTextureBank textures;
    const auto sprite_h =
        textures.register_slot("panel_frame", 1u, 32u, 32u, UiUvRect{}, UiNineSliceBorders{4.0f, 4.0f, 4.0f, 4.0f});
    REQUIRE(sprite_h.has_value());

    UiDataStore store;
    CHECK(store.set("player.hp", i64{80}));
    CHECK(store.set("player.name", Str{"Runner"}));
    CHECK(store.set("show_banner", true));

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

    const auto doc = parse_ui_document_toml(kToml);
    REQUIRE(doc.has_value());
    const UiResolvedTree tree = build_ui_tree(*doc, store, 640.0f, 360.0f);

    UiMarkdownLayoutCache md_cache_tree;
    UiMarkdownLayoutCache md_cache;
    FrameArena frame_arena{usize{1} * 1024u * 1024u, usize{64} * 1024u};
    const UiSpriteSpec* spec = textures.get_by_name("panel_frame");
    REQUIRE(spec != nullptr);
    constexpr StrView kCachedMd = "# Cached\n\n```txt\nbody\n```";

    // Warm up both FrameArena pages and populate both markdown layout caches.
    for (int w = 0; w < 2; ++w) {
        frame_arena.swap(false);
        ArenaUiDrawList draw_list(frame_arena.current());
        (void)emit_ui_tree_quads(draw_list, tree, textures, md_cache_tree, 10u);
        (void)emit_sprite_quads(draw_list, *spec, UiRect{0.0f, 0.0f, 64.0f, 48.0f}, Vec4{1.0f}, 20u);
        const MarkdownLayout& md = md_cache.get_or_build(kCachedMd, 320.0f);
        (void)render_markdown_to_draw_list(draw_list, md, UiRect{0.0f, 0.0f, 320.0f, 200.0f}, 30u);
    }
    const u64 builds_after_warmup = md_cache.rebuild_count();
    CHECK(md_cache_tree.rebuild_count() == 1u);
    CHECK(builds_after_warmup == 1u);

    fixtures::AllocationCounter steady_counter;
    usize emitted_total = 0u;
    i64 hp_sum = 0;
    for (int frame = 0; frame < 120; ++frame) {
        frame_arena.swap(false);
        ArenaUiDrawList draw_list(frame_arena.current());
        hp_sum += store.get_int("player.hp").value_or(0);
        const auto name = store.get_string("player.name");
        REQUIRE(name.has_value());
        emitted_total += emit_ui_tree_quads(draw_list, tree, textures, md_cache_tree, 10u);
        emitted_total += emit_sprite_quads(draw_list, *spec, UiRect{0.0f, 0.0f, 64.0f, 48.0f}, Vec4{1.0f}, 20u);
        const MarkdownLayout& md = md_cache.get_or_build(kCachedMd, 320.0f);
        emitted_total += render_markdown_to_draw_list(draw_list, md, UiRect{0.0f, 0.0f, 320.0f, 200.0f}, 30u);
    }
    const u64 steady_allocs = steady_counter.finish();

    CHECK(hp_sum == 120 * 80);
    CHECK(emitted_total > 0u);
    CHECK(md_cache_tree.rebuild_count() == 1u);
    CHECK(md_cache.rebuild_count() == builds_after_warmup);
    REQUIRE_MESSAGE(steady_allocs == 0u, "steady-state UI/markdown/texture/data-store loop allocated on heap!");
}

} // namespace
