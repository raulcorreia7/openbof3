#include <engine/client/frame_graph.hpp>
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

} // namespace
