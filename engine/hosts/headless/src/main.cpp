#include <engine/core/asset_store.hpp>
#include <engine/core/clock.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/world.hpp>
#include <foundation/host/directory_mount.hpp>
#include <foundation/io/vfs.hpp>
#include <foundation/paths/utf8.hpp>

#include <array>
#include <atomic>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <new>
#include <string>
#include <toml++/toml.hpp>
#include <utility>
#include <vector>

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
namespace {
thread_local bool g_count_steady_allocs = false;
std::atomic<engine::types::u64> g_steady_alloc_count{0};
} // namespace

  #if defined(__GNUC__) || defined(__clang__)
    #define HEADLESS_NOINLINE __attribute__((noinline))
  #else
    #define HEADLESS_NOINLINE
  #endif

HEADLESS_NOINLINE void* operator new(engine::types::usize size) {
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
HEADLESS_NOINLINE void operator delete(void* ptr, engine::types::usize) noexcept {
    std::free(ptr);
}
#endif

namespace {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

constexpr u64 kDefaultRngSeed = 0xC0FFEE42ULL;
constexpr u64 kDummyPipelineHash = 0x1234ULL;

struct HostOptions {
    Str pack_dir;
    Str game_lib;
    u32 ticks = 120;
    bool verify_zero_alloc = false;
    bool verify_formats = false;
    bool physics = false;
};

struct MountedPack {
    std::shared_ptr<const foundation::io::mount> mount;
    Str pack_id;
    Str pack_kind;
};

bool match_value_arg(int argc, char** argv, int& index, StrView flag, StrView& out_value) noexcept {
    if (StrView(argv[index]) != flag || index + 1 >= argc) return false;
    out_value = argv[++index];
    return true;
}

void print_usage(cstr program) {
    std::cout << "Usage: " << program
              << " --pack <dir> [--game <lib.so>] [--ticks N] [--physics] [--verify-zero-alloc] [--verify-formats]\n";
}

bool parse_single_flag(StrView arg, HostOptions& opts) noexcept {
    if (arg == "--verify-zero-alloc") {
        opts.verify_zero_alloc = true;
        return true;
    }
    if (arg == "--physics") {
        opts.physics = true;
        return true;
    }
    if (arg == "--verify-formats") {
        opts.verify_formats = true;
        return true;
    }
    return false;
}

Opt<int> parse_host_options(int argc, char** argv, HostOptions& opts) {
    for (int i = 1; i < argc; ++i) {
        const StrView arg(argv[i]);
        StrView value{};
        if (match_value_arg(argc, argv, i, "--pack", value)) {
            opts.pack_dir = Str(value);
        } else if (match_value_arg(argc, argv, i, "--game", value)) {
            opts.game_lib = Str(value);
        } else if (match_value_arg(argc, argv, i, "--ticks", value)) {
            u32 parsed_ticks = 0u;
            const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed_ticks);
            if (ec == std::errc{} && ptr == value.data() + value.size()) opts.ticks = parsed_ticks;
        } else if (parse_single_flag(arg, opts)) {
            continue;
        } else if (arg == "--help" || arg == "-h") {
            print_usage(argc > 0 ? argv[0] : "headless");
            return 0;
        }
    }

    if (opts.pack_dir.empty()) {
        std::cerr << "headless: --pack <dir> is required\n";
        return 2;
    }
    return std::nullopt;
}

bool parse_pack_manifest(const foundation::io::mount& mount, StrView pack_dir, Str& pack_id, Str& pack_kind) {
    try {
        constexpr usize kMaxManifestBytes = 16u << 20;
        const auto manifest = foundation::io::read_text(mount, "pack.toml", kMaxManifestBytes);
        if (!manifest && manifest.error() != foundation::io::vfs_error::not_found) {
            std::cerr << "headless: failed to read pack.toml: " << foundation::io::vfs_error_name(manifest.error())
                      << '\n';
            return false;
        }
        if (!manifest || manifest->empty()) {
            std::cerr << "headless: missing or empty pack.toml in " << pack_dir << '\n';
            return false;
        }
        toml::table root = toml::parse(*manifest);
        const toml::table* sec = root["pack"].as_table();
        if (!sec) sec = &root;
        pack_id = Str((*sec)["id"].value_or(StrView{}));
        pack_kind = Str((*sec)["type"].value_or((*sec)["kind"].value_or(StrView{})));
        if (pack_id.empty() || pack_kind.empty()) {
            std::cerr << "headless: pack.toml missing id or type/kind\n";
            return false;
        }
        return true;
    } catch (const toml::parse_error& err) {
        std::cerr << "headless: failed to parse pack.toml: " << err.description() << '\n';
        return false;
    }
}

Opt<MountedPack> mount_pack_dirs(StrView pack_dir) {
    const auto mount = foundation::host::make_directory_mount(foundation::paths::path_from_utf8(pack_dir));
    if (!mount) {
        std::cerr << "headless: failed to mount pack directory: " << foundation::io::vfs_error_name(mount.error())
                  << '\n';
        return std::nullopt;
    }

    MountedPack packed{};
    if (!parse_pack_manifest(**mount, pack_dir, packed.pack_id, packed.pack_kind)) {
        return std::nullopt;
    }
    packed.mount = *mount;
    return packed;
}

u32 configure_game_world(engine::sim::SimWorld& world, bool enable_physics) {
    if (!enable_physics) return 0;
    auto& physics = world.registry().ctx().emplace<engine::sim::PhysicsWorld>();
    engine::sim::Heightfield hf{};
    hf.width = 16;
    hf.depth = 16;
    hf.heights.assign(16u * 16u, 0.0f);
    physics.set_heightfield(std::move(hf));
    engine::sim::CharacterBody body{};
    body.position = Vec3{4.0f, 1.0f, 4.0f};
    return physics.create_character(body);
}

bool load_mod_scripts(const foundation::io::mount& mount, const Str& pack_id, usize max_script_bytes,
                      engine::sim::ModScriptSet& mod_scripts) {
    mod_scripts.mod_id = pack_id;
    for (const auto& [path, destination] : {std::pair{"data.luau", &mod_scripts.data_luau},
                                            std::pair{"data-updates.luau", &mod_scripts.data_updates_luau},
                                            std::pair{"data-final-fixes.luau", &mod_scripts.data_final_fixes_luau},
                                            std::pair{"control.luau", &mod_scripts.control_luau}}) {
        auto script = foundation::io::read_text(mount, path, max_script_bytes);
        if (!script) {
            if (script.error() == foundation::io::vfs_error::not_found) continue;
            std::cerr << "headless: failed to read " << path << ": " << foundation::io::vfs_error_name(script.error())
                      << '\n';
            return false;
        }
        *destination = std::move(*script);
    }
    return true;
}

engine::sim::PhysicsWorld* find_physics(engine::sim::SimWorld& world, bool enable_physics) noexcept {
    return enable_physics ? world.registry().ctx().find<engine::sim::PhysicsWorld>() : nullptr;
}

u64 run_tick_loop(engine::sim::SimWorld& world, engine::sim::GameHost& game_host, engine::rhi::Device& rhi_device,
                  engine::rhi::PipelineHandle pso, const HostOptions& opts) {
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
        engine::rhi::RenderPassDesc pass{};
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

void print_telemetry(const MountedPack& packed, const HostOptions& opts, const engine::sim::LuauHost& luau,
                     const engine::sim::PhysicsWorld* physics, u32 body_id, u64 steady_allocs) {
    const auto* final_body = physics ? physics->character(body_id) : nullptr;
    std::cout << "headless_telemetry"
              << " pack_id=" << packed.pack_id << " pack_type=" << packed.pack_kind << " ticks=" << opts.ticks
              << " prototypes=" << luau.prototypes().total_count()
              << " physics_hash=" << (physics ? physics->state_hash() : 0u)
              << " body_y=" << (final_body ? final_body->position.y : 0.0f)
              << " rhi_backend=" << static_cast<u32>(engine::rhi::Device::backend())
              << " steady_state_allocs=" << steady_allocs << '\n';
}

bool verify_standard_formats(engine::core::FormatAdapterRegistry& registry);

int run_headless_host(const HostOptions& opts) {
    const auto packed = mount_pack_dirs(opts.pack_dir);
    if (!packed) return 2;

    engine::core::JobSystem jobs(2);
    engine::core::AsyncVfs vfs(jobs);
    vfs.add_mount(packed->mount, 100, packed->pack_id);

    engine::core::AssetStore assets(vfs);
    engine::core::FormatAdapterRegistry adapters;
    engine::core::register_standard_format_adapters(adapters);
    engine::core::register_standard_format_adapters(assets);

    if (opts.verify_formats && !verify_standard_formats(adapters)) {
        std::cerr << "headless: standard format adapter verification failed\n";
        return 3;
    }

    engine::core::RngHub rng(kDefaultRngSeed);
    engine::sim::SimWorld world;
    const u32 body_id = configure_game_world(world, opts.physics);

    constexpr engine::sim::LuauQuotas quotas{};
    engine::sim::LuauHost luau(world, quotas);
    std::array<engine::sim::ModScriptSet, 1> ordered_mods{};
    auto& mod_scripts = ordered_mods.front();
    if (!load_mod_scripts(*packed->mount, packed->pack_id, quotas.max_script_bytes, mod_scripts)) return 4;
    if (auto s1 = luau.run_stage1_data(ordered_mods); !s1) {
        std::cerr << "headless: data stage failed: " << s1.error().message << '\n';
        return 4;
    }
    luau.prototypes().freeze();

    // Register the game's base systems before any control script installs overrides.
    engine::sim::GameHost game_host(world, &jobs, &assets, &engine::core::global_interner(), &rng);
    if (!opts.game_lib.empty()) {
        auto& bridge = world.registry().ctx().emplace<engine::sim::HostBridge>();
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

    engine::rhi::Device rhi_device;
    const auto pso = rhi_device.create_pipeline(
        engine::rhi::PipelineDesc{engine::core::StrId{"headless.pass"}, kDummyPipelineHash, "headless_pso"});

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

bool verify_standard_formats(engine::core::FormatAdapterRegistry& registry) {
    using namespace engine::core;
    const StrId required[] = {kFormatPng, kFormatKtx2, kFormatGltf, kFormatWebm, kFormatToml, kFormatJson, kFormatCsv};
    for (StrId fmt : required) {
        if (!registry.has_adapter(fmt)) {
            std::cerr << "headless: missing registered standard format adapter\n";
            return false;
        }
    }

    // Exercise TOML, JSON, CSV, PNG, and glTF 2.0 decoders through FormatAdapterRegistry
    const Str sample_toml = "title = \"sandbox\"\nversion = 1\n";
    auto toml_res =
        registry.decode(kFormatToml, ByteSpan{reinterpret_cast<const byte*>(sample_toml.data()), sample_toml.size()});
    if (!toml_res) return false;

    const Str sample_json = "{\"ok\":true}";
    auto json_res =
        registry.decode(kFormatJson, ByteSpan{reinterpret_cast<const byte*>(sample_json.data()), sample_json.size()});
    if (!json_res) return false;

    const Str sample_csv = "id,value\nrover,42\n";
    auto csv_res =
        registry.decode(kFormatCsv, ByteSpan{reinterpret_cast<const byte*>(sample_csv.data()), sample_csv.size()});
    if (!csv_res) return false;

    // Minimal valid 1x1 RGBA PNG image (69 bytes)
    static constexpr u8 png_bytes[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
        0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
        0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
    };
    auto png_res = registry.decode(kFormatPng, ByteSpan{reinterpret_cast<const byte*>(png_bytes), sizeof(png_bytes)});
    if (!png_res) return false;

    // Minimal valid glTF 2.0 JSON
    const Str sample_gltf = R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"name":"root"}]})";
    auto gltf_res =
        registry.decode(kFormatGltf, ByteSpan{reinterpret_cast<const byte*>(sample_gltf.data()), sample_gltf.size()});
    return static_cast<bool>(gltf_res);
}

} // namespace

int main(int argc, char** argv) {
    HostOptions opts{};
    if (const auto exit_code = parse_host_options(argc, argv, opts)) {
        return *exit_code;
    }
    return run_headless_host(opts);
}
