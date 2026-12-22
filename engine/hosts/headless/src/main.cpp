#include <engine/base/asset_store.hpp>
#include <engine/base/format_adapters.hpp>
#include <engine/base/io/async_vfs.hpp>
#include <engine/base/jobs.hpp>
#include <engine/base/rng.hpp>
#include <engine/base/strings.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/world.hpp>

#include "options.hpp"

#include <array>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <new>
#include <utility>

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
namespace {
thread_local bool g_count_steady_allocs = false;
std::atomic<core::u64> g_steady_alloc_count{0};
} // namespace

  #if defined(__GNUC__) || defined(__clang__)
    #define HEADLESS_NOINLINE __attribute__((noinline))
  #else
    #define HEADLESS_NOINLINE
  #endif

HEADLESS_NOINLINE void* operator new(core::usize size) {
    if (g_count_steady_allocs) {
        g_steady_alloc_count.fetch_add(1, std::memory_order_relaxed);
    }
    void* p = std::malloc(size == 0 ? 1 : size);
    if (!p) throw std::bad_alloc();
    return p;
}
HEADLESS_NOINLINE void operator delete(void* ptr) noexcept {
    std::free(ptr);
}
HEADLESS_NOINLINE void operator delete(void* ptr, core::usize) noexcept {
    std::free(ptr);
}
#endif

namespace {

using namespace core;
using headless::HostOptions;
using headless::MountedPack;

constexpr u64 kDefaultRngSeed = 0xC0FFEE42ULL;
constexpr u64 kDummyPipelineHash = 0x1234ULL;

u32 configure_game_world(sim::SimWorld& world, bool enable_physics) {
    if (!enable_physics) return 0;
    auto& physics = world.registry().ctx().emplace<sim::PhysicsWorld>();
    sim::Heightfield hf{};
    hf.width = 16;
    hf.depth = 16;
    hf.heights.assign(16u * 16u, 0.0f);
    physics.set_heightfield(std::move(hf));
    sim::CharacterBody body{};
    body.position = Vec3{4.0f, 1.0f, 4.0f};
    return physics.create_character(body);
}

sim::PhysicsWorld* find_physics(sim::SimWorld& world, bool enable_physics) noexcept {
    return enable_physics ? world.registry().ctx().find<sim::PhysicsWorld>() : nullptr;
}

u64 run_tick_loop(sim::SimWorld& world, sim::GameHost& game_host, rhi::Device& rhi_device, rhi::PipelineHandle pso,
                  const HostOptions& opts) {
    constexpr f64 kDt = 1.0 / 60.0;
    [[maybe_unused]] constexpr u32 kWarmupTicks = 10;

    for (u32 tick = 0; tick < opts.ticks; ++tick) {
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        if (opts.verify_zero_alloc && tick == kWarmupTicks) {
            g_steady_alloc_count.store(0, std::memory_order_relaxed);
            g_count_steady_allocs = true;
        }
#endif
        world.begin_frame(kDt);
        game_host.tick(kDt);
        if (auto* physics = find_physics(world, opts.physics)) {
            physics->step(static_cast<f32>(kDt));
        }

        const auto cmd = rhi_device.begin_command_list();
        rhi::RenderPassDesc pass{};
        pass.debug_name = "headless_main";
        rhi_device.cmd_begin_pass(cmd, pass);
        rhi_device.cmd_bind_pipeline(cmd, pso);
        rhi_device.cmd_draw(cmd, 3, 1);
        rhi_device.cmd_end_pass(cmd);
        (void)rhi_device.submit(cmd);

        world.end_frame();
    }

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_count_steady_allocs = false;
    return g_steady_alloc_count.load(std::memory_order_relaxed);
#else
    return 0;
#endif
}

void print_telemetry(const MountedPack& packed, const HostOptions& opts, const sim::LuauHost& luau,
                     const sim::PhysicsWorld* physics, u32 body_id, u64 steady_allocs) {
    const auto* final_body = physics ? physics->character(body_id) : nullptr;
    std::cout << "headless_telemetry"
              << " pack_id=" << packed.pack_id << " pack_type=" << packed.pack_kind << " ticks=" << opts.ticks
              << " prototypes=" << luau.prototypes().total_count()
              << " physics_hash=" << (physics ? physics->state_hash() : 0u)
              << " body_y=" << (final_body ? final_body->position.y : 0.0f)
              << " rhi_backend=" << static_cast<u32>(rhi::Device::backend()) << " steady_state_allocs=" << steady_allocs
              << '\n';
}

int run_headless_host(const HostOptions& opts) {
    const auto packed = headless::mount_pack_dirs(opts.pack_dir);
    if (!packed) return 2;

    core::JobSystem jobs(2);
    io::AsyncVFS vfs(jobs);
    vfs.add_mount(packed->mount, 100, packed->pack_id);

    core::AssetStore assets(vfs);
    core::FormatAdapterRegistry adapters;
    core::register_standard_format_adapters(adapters);
    core::register_standard_format_adapters(assets);

    if (opts.verify_formats && !headless::verify_standard_formats(adapters)) {
        std::cerr << "headless: standard format adapter verification failed\n";
        return 3;
    }

    core::RNGHub rng(kDefaultRngSeed);
    sim::SimWorld world;
    const u32 body_id = configure_game_world(world, opts.physics);

    constexpr sim::LuauQuotas quotas{};
    sim::LuauHost luau(world, quotas);
    std::array<sim::ModScriptSet, 1> ordered_mods{};
    auto& mod_scripts = ordered_mods.front();
    if (!headless::load_mod_scripts(*packed->mount, packed->pack_id, quotas.max_script_bytes, mod_scripts)) return 4;
    if (auto s1 = luau.run_stage1_data(ordered_mods); !s1) {
        std::cerr << "headless: data stage failed: " << s1.error().message << '\n';
        return 4;
    }
    luau.prototypes().freeze();

    // Register the game's base systems before any control script installs overrides.
    sim::GameHost game_host(world, &jobs, &assets, &core::global_interner(), &rng);
    if (!opts.game_lib.empty()) {
        auto& bridge = world.registry().ctx().emplace<sim::HostBridge>();
        bridge.width = bridge.height = 0;
        if (!game_host.load_dynamic(opts.game_lib)) {
            std::cerr << "headless: failed to load game module: " << opts.game_lib << '\n';
            return 5;
        }
    }

    if (!mod_scripts.control_luau.empty()) {
        if (auto s2 = luau.run_stage2_control(ordered_mods); !s2) {
            std::cerr << "headless: control.luau failed: " << s2.error().message << '\n';
            return 4;
        }
    }

    rhi::Device rhi_device;
    const auto pso =
        rhi_device.create_pipeline(rhi::PipelineDesc{core::StrID{"headless.pass"}, kDummyPipelineHash, "headless_pso"});

    const u64 steady_allocs = run_tick_loop(world, game_host, rhi_device, pso, opts);

    if (game_host.is_loaded()) {
        game_host.unload();
    }

    print_telemetry(*packed, opts, luau, find_physics(world, opts.physics), body_id, steady_allocs);

    if (opts.verify_zero_alloc && steady_allocs != 0) {
        std::cerr << "headless: ZeroFrameAllocations FAILED (steady_state_allocs=" << steady_allocs << ")\n";
        return 6;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    HostOptions opts{};
    if (const auto exit_code = headless::parse_host_options(argc, argv, opts)) {
        return *exit_code;
    }
    return run_headless_host(opts);
}
