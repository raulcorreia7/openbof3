#include <engine/client/frame_graph.hpp>
#include <engine/core/arena.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/world.hpp>

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <new>
#include <stdexcept>

namespace {

std::atomic<bool> g_count_allocs{false};
std::atomic<std::uint64_t> g_alloc_count{0};

} // namespace

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
void* operator new(std::size_t size) {
    if (g_count_allocs.load(std::memory_order_relaxed)) {
        g_alloc_count.fetch_add(1, std::memory_order_relaxed);
    }
    void* p = std::malloc(size == 0 ? 1 : size);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}
#endif

namespace {

using namespace engine::client;
using namespace engine::core;
using namespace engine::rhi;
using namespace engine::sim;
using namespace engine::core::literals;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void run_zero_frame_allocations_test() {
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
        check(scratch != nullptr, "warmup FrameArena alloc failed");
        world.tick(1.0 / 60.0);
        const FrameStats st = fg.execute(device);
        check(st.pass_count == 3u, "warmup FrameGraph pass count mismatch");
    }

    // Measure 120 steady-state frames: MUST incur ZERO heap allocations!
    g_alloc_count.store(0, std::memory_order_release);
    g_count_allocs.store(true, std::memory_order_release);

    u64 acc_hash = 0;
    for (int frame = 0; frame < 120; ++frame) {
        frame_arena.swap(false);
        auto* per_frame = frame_arena.current().alloc<Vec4>(128);
        per_frame[0] = Vec4{static_cast<f32>(frame), 1.0f, 2.0f, 3.0f};
        world.tick(1.0 / 60.0);
        const FrameStats st = fg.execute(device);
        acc_hash ^= st.frame_hash;
    }

    g_count_allocs.store(false, std::memory_order_release);
    const u64 steady_allocs = g_alloc_count.load(std::memory_order_acquire);

    std::cout << "ZeroFrameAllocations: 120 steady-state frames, heap_allocs=" << steady_allocs << ", hash=" << acc_hash
              << "\n";
    check(steady_allocs == 0u, "steady-state frame performed unexpected heap allocations!");

    device.destroy_pipeline(pso);
}

} // namespace

int main() {
    try {
        run_zero_frame_allocations_test();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
