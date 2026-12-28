#include <engine/core/asset_store.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/modding/provider_mount.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/runtime.hpp>

#include "options.hpp"

#include <array>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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

constexpr u64 kDummyPipelineHash = 0x1234ULL;
constexpr u32 kSmokeHeightfieldDim = 16;
constexpr f32 kSmokeBodySpawnXZ = 4.0f;
constexpr u32 kSmokeDrawVertexCount = 3;
constexpr int kExitFormatCheckFailed = 3;
constexpr int kExitModLoadFailed = 4;
constexpr int kExitGameLoadFailed = 5;
constexpr int kExitZeroAllocFailed = 6;

u32 ConfigureGameWorld(sim::SimRuntime& runtime, bool enable_physics) {
    if (!enable_physics) return 0;
    auto& physics = runtime.EnablePhysics();
    sim::Heightfield hf{};
    hf.width = kSmokeHeightfieldDim;
    hf.depth = kSmokeHeightfieldDim;
    hf.heights.assign(static_cast<usize>(kSmokeHeightfieldDim) * kSmokeHeightfieldDim, 0.0f);
    physics.SetHeightfield(std::move(hf));
    sim::CharacterBody body{};
    body.position = Vec3{kSmokeBodySpawnXZ, 1.0f, kSmokeBodySpawnXZ};
    return physics.CreateCharacter(body);
}

sim::PhysicsWorld* FindPhysics(sim::SimRuntime& runtime, bool enable_physics) noexcept {
    return enable_physics ? runtime.Physics() : nullptr;
}

void WriteOracleTraceTick(std::ofstream& out, u32 tick, sim::GameHost& game_host, const sim::PhysicsWorld* physics,
                          u32 body_id, u64 seed) {
    if (game_host.IsLoaded()) {
        Str oracle_json{};
        if (!game_host.QueryDomainJson("oracle", oracle_json) || oracle_json.size() < 2u ||
            oracle_json.front() != '{' || oracle_json.back() != '}') {
            throw std::runtime_error("oracle trace query failed for loaded game module at tick " +
                                     std::to_string(tick));
        }
        out << "{\"tick\":" << tick << R"(,"provenance":"game_module","fallback":false,)" << oracle_json.substr(1u)
            << '\n';
        return;
    }
    const auto* body = physics ? physics->Character(body_id) : nullptr;
    out << "{\"tick\":" << tick << R"(,"provenance":"headless_fallback","fallback":true,"rng":)" << (seed ^ u64{tick})
        << ",\"physics_hash\":" << (physics ? physics->StateHash() : 0u)
        << ",\"body_y\":" << (body ? body->position.y : 0.0f) << "}\n";
}

u64 RunTickLoop(sim::SimRuntime& world, sim::GameHost& game_host, rhi::Device& rhi_device, rhi::PipelineHandle pso,
                const HostOptions& opts, u32 body_id, std::ofstream* oracle_out) {
    constexpr f64 kDt = 1.0 / 60.0;
    [[maybe_unused]] constexpr u32 kWarmupTicks = 10;

    for (u32 tick = 0; tick < opts.ticks; ++tick) {
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        if (opts.verify_zero_alloc && tick == kWarmupTicks) {
            g_steady_alloc_count.store(0, std::memory_order_relaxed);
            g_count_steady_allocs = true;
        }
#endif
        world.BeginFrame(kDt);
        game_host.Tick(kDt);
        auto* physics = FindPhysics(world, opts.physics);
        if (physics != nullptr) {
            physics->Step(static_cast<f32>(kDt));
        }

        const auto cmd = rhi_device.BeginCommandList();
        rhi::RenderPassDesc pass{};
        pass.debug_name = "headless_main";
        rhi_device.CmdBeginPass(cmd, pass);
        rhi_device.CmdBindPipeline(cmd, pso);
        rhi_device.CmdDraw(cmd, kSmokeDrawVertexCount, 1);
        rhi_device.CmdEndPass(cmd);
        (void)rhi_device.Submit(cmd);

        world.EndFrame();
        if (oracle_out != nullptr && oracle_out->good()) {
            WriteOracleTraceTick(*oracle_out, tick, game_host, physics, body_id, opts.seed);
        }
    }

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_count_steady_allocs = false;
    return g_steady_alloc_count.load(std::memory_order_relaxed);
#else
    return 0;
#endif
}

void PrintTelemetry(const MountedPack& packed, const HostOptions& opts, const sim::LuauHost& luau,
                    const sim::PhysicsWorld* physics, u32 body_id, u64 steady_allocs) {
    const auto* final_body = physics ? physics->Character(body_id) : nullptr;
    std::cout << "headless_telemetry"
              << " pack_id=" << packed.pack_id << " pack_type=" << packed.pack_kind << " precision=" << opts.precision
              << " ticks=" << opts.ticks << " prototypes=" << luau.Prototypes().TotalCount()
              << " physics_hash=" << (physics ? physics->StateHash() : 0u)
              << " body_y=" << (final_body ? final_body->position.y : 0.0f)
              << " rhi_backend=" << static_cast<u32>(rhi::Device::Backend()) << " steady_state_allocs=" << steady_allocs
              << '\n';
}

bool HeadlessVfsStat(void* ctx, cstr path, u64* out_size, bool* out_dir, bool* out_exists) {
    const auto* vfs = static_cast<const io::AsyncVFS*>(ctx);
    if (!vfs || !path) return false;
    const auto snap = vfs->Snapshot();
    const auto st = snap.Stat(path);
    if (!st) {
        if (out_exists) *out_exists = false;
        return true;
    }
    if (out_size) *out_size = st->size;
    if (out_dir) *out_dir = st->directory;
    if (out_exists) *out_exists = true;
    return true;
}

bool HeadlessVfsRead(void* ctx, cstr path, u8* out, usize capacity, usize* out_size) {
    const auto* vfs = static_cast<const io::AsyncVFS*>(ctx);
    if (!vfs || !path || !out_size) return false;
    const auto snap = vfs->Snapshot();
    const auto st = snap.Stat(path);
    if (!st || st->directory) return false;
    *out_size = static_cast<usize>(st->size);
    if (st->size > capacity || (st->size > 0u && !out)) return false;
    if (st->size == 0u) return true;
    const auto read = snap.ReadRange(path, 0u, std::span<std::byte>{reinterpret_cast<std::byte*>(out), *out_size});
    if (!read) return false;
    *out_size = *read;
    return true;
}

bool HeadlessVfsPrefetch(void* ctx, cstr path) {
    auto* vfs = static_cast<io::AsyncVFS*>(ctx);
    if (!vfs || !path) return false;
    vfs->ReadAsync(path, [](io::AsyncVFS::ReadResult) {});
    return true;
}

void BindHeadlessVfs(sim::HostBridge& bridge, io::AsyncVFS& vfs) noexcept {
    bridge.vfs_provider.context = &vfs;
    bridge.vfs_provider.stat_file = HeadlessVfsStat;
    bridge.vfs_provider.read_file = HeadlessVfsRead;
    bridge.vfs_provider.prefetch_file = HeadlessVfsPrefetch;
}

Str PackKindLabel(modding::PackKind kind) {
    switch (kind) {
    case modding::PackKind::Base:
        return "base";
    case modding::PackKind::Dlc:
        return "dlc";
    case modding::PackKind::Mod:
        return "mod";
    case modding::PackKind::TotalConversion:
        return "total_conversion";
    }
    return "mod";
}

Opt<MountedPack> StageAndPublishHeadlessMounts(io::AsyncVFS& vfs, const HostOptions& opts) {
    std::vector<modding::MountStageInput> inputs;
    for (const StrView spec : opts.providers) {
        const usize eq = spec.find('=');
        const StrView lib = spec.substr(0u, eq);
        const StrView src = spec.substr(eq + 1u);
        auto mounted = modding::LoadMountProvider(lib, src);
        if (!mounted) {
            std::cerr << "headless: failed to mount provider " << lib << ": " << mounted.error() << '\n';
            return std::nullopt;
        }
        inputs.push_back(modding::MountStageInput{modding::MountLayerKind::Provider, Str{"provider:"} + Str{lib},
                                                  std::move(*mounted)});
    }

    const auto fs_path = core::PathFromUtf8(opts.pack_dir);
    std::error_code ec;
    const bool is_dir = std::filesystem::is_directory(fs_path, ec);
    auto pack_mount = is_dir ? platform::MakeDirectoryMount(fs_path) : platform::MakeZipMount(fs_path);
    if (!pack_mount) {
        std::cerr << "headless: failed to mount pack: " << io::VfsErrorName(pack_mount.error()) << '\n';
        return std::nullopt;
    }
    inputs.push_back(
        modding::MountStageInput{modding::MountLayerKind::DeclaredPack, opts.pack_dir, std::move(*pack_mount)});

    auto staged = modding::PackPlanner::StageMountStack(inputs, modding::SemVer{1, 0, 0}, true);
    if (!staged) {
        std::cerr << "headless: pack staging failed for '" << staged.error().pack_id << "': " << staged.error().detail
                  << '\n';
        return std::nullopt;
    }
    (void)modding::PackPlanner::PublishMountStack(vfs, *staged);

    for (const modding::StagedMountEntry& entry : staged->entries) {
        if (entry.layer_kind == modding::MountLayerKind::DeclaredPack && entry.manifest.has_value()) {
            return MountedPack{entry.mount, entry.manifest->id, PackKindLabel(entry.manifest->kind)};
        }
    }
    std::cerr << "headless: no active pack remained after staging\n";
    return std::nullopt;
}

bool LoadHeadlessGameModule(sim::SimRuntime& world, sim::GameHost& game_host, io::AsyncVFS& vfs,
                            const HostOptions& opts) {
    if (opts.game_lib.empty()) return true;
    auto& bridge = world.Bridge();
    bridge.width = bridge.height = 0;
    if (!opts.save_dir.empty()) bridge.profile_dir = opts.save_dir;
    bridge.perf.vanilla_mode = opts.vanilla;
    {
        using core::operator""_id;
        bridge.reload_options.emplace_back("precision"_id, opts.precision == "modern" ? 1 : 0);
    }
    BindHeadlessVfs(bridge, vfs);
    if (!game_host.LoadDynamic(opts.game_lib, nullptr, false)) {
        std::cerr << "headless: failed to load game module: " << opts.game_lib << '\n';
        return false;
    }
    Str ignored_reply{};
    if (opts.precision == "modern") (void)game_host.ExecDevCommand("precision modern", ignored_reply);
    if (!opts.difficulty.empty()) (void)game_host.ExecDevCommand("difficulty " + opts.difficulty, ignored_reply);
    if (opts.dragon_tier >= 0) {
        (void)game_host.ExecDevCommand("dragon_tier " + std::to_string(opts.dragon_tier), ignored_reply);
    }
    if (opts.party_limit >= 0) {
        (void)game_host.ExecDevCommand("party_limit " + std::to_string(opts.party_limit), ignored_reply);
    }
    if (opts.encounter_rate >= 0) {
        (void)game_host.ExecDevCommand("encounter_rate " + std::to_string(opts.encounter_rate), ignored_reply);
    }
    if (opts.exp_mult >= 0) {
        (void)game_host.ExecDevCommand("exp_mult " + std::to_string(opts.exp_mult), ignored_reply);
    }
    if (opts.currency_mult >= 0) {
        (void)game_host.ExecDevCommand("currency_mult " + std::to_string(opts.currency_mult), ignored_reply);
    }
    if (opts.auto_battle) (void)game_host.ExecDevCommand("auto_battle on", ignored_reply);
    if (opts.no_autosave) (void)game_host.ExecDevCommand("autosave off", ignored_reply);
    if (opts.vanilla) (void)game_host.ExecDevCommand("vanilla on", ignored_reply);
    return true;
}

int RunHeadlessHost(const HostOptions& opts) {
    core::JobSystem jobs(2);
    io::AsyncVFS vfs(jobs);
    const auto packed = StageAndPublishHeadlessMounts(vfs, opts);
    if (!packed) return 2;

    core::AssetSystem assets(vfs);
    core::FormatRegistry adapters;
    core::RegisterStandardFormatAdapters(adapters);
    core::RegisterStandardFormatAdapters(assets);
    if (opts.verify_formats && !headless::VerifyStandardFormats(adapters)) {
        std::cerr << "headless: standard format adapter verification failed\n";
        return kExitFormatCheckFailed;
    }

    core::RNGHub rng(opts.seed);
    sim::SimRuntime world;
    const u32 body_id = ConfigureGameWorld(world, opts.physics);

    constexpr sim::LuauQuotas kQuotas{};
    sim::LuauHost luau(world, kQuotas);
    std::array<sim::ModScriptSet, 1> ordered_mods{};
    auto& mod_scripts = ordered_mods.front();
    if (!headless::LoadModScripts(*packed->mount, packed->pack_id, kQuotas.max_script_bytes, mod_scripts))
        return kExitModLoadFailed;
    if (auto s1 = luau.RunStage1Data(ordered_mods); !s1) {
        std::cerr << "headless: data stage failed: " << s1.error().message << '\n';
        return kExitModLoadFailed;
    }
    luau.Prototypes().Freeze();

    sim::GameHost game_host(world, &jobs, &assets, &core::GlobalInterner(), &rng);
    if (!LoadHeadlessGameModule(world, game_host, vfs, opts)) return kExitGameLoadFailed;
    if (!mod_scripts.control_luau.empty()) {
        if (auto s2 = luau.RunStage2Control(ordered_mods); !s2) {
            std::cerr << "headless: control.luau failed: " << s2.error().message << '\n';
            return kExitModLoadFailed;
        }
    }

    rhi::Device rhi_device;
    const auto pso =
        rhi_device.CreatePipeline(rhi::PipelineDesc{core::StrID{"headless.pass"}, kDummyPipelineHash, "headless_pso"});
    std::ofstream oracle_stream{};
    std::ofstream* oracle_ptr = nullptr;
    if (!opts.oracle_trace.empty()) {
        oracle_stream.open(core::PathFromUtf8(opts.oracle_trace), std::ios::binary | std::ios::trunc);
        if (!oracle_stream.good()) {
            std::cerr << "headless: failed to open --oracle-trace path: " << opts.oracle_trace << '\n';
            return 2;
        }
        oracle_ptr = &oracle_stream;
    }
    const u64 steady_allocs = RunTickLoop(world, game_host, rhi_device, pso, opts, body_id, oracle_ptr);
    if (oracle_ptr != nullptr) oracle_stream.flush();
    if (game_host.IsLoaded()) game_host.Unload();
    PrintTelemetry(*packed, opts, luau, FindPhysics(world, opts.physics), body_id, steady_allocs);
    if (opts.verify_zero_alloc && steady_allocs != 0) {
        std::cerr << "headless: ZeroFrameAllocations FAILED (steady_state_allocs=" << steady_allocs << ")\n";
        return kExitZeroAllocFailed;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        HostOptions opts{};
        if (const auto exit_code = headless::ParseHostOptions(argc, argv, opts)) {
            return *exit_code;
        }
        return RunHeadlessHost(opts);
    } catch (const std::exception& ex) {
        std::cerr << "headless: fatal error: " << ex.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "headless: unknown fatal error\n";
        return 1;
    }
}
