#include <engine/core/asset_store.hpp>
#include <engine/core/crash_report.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/save/archive.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/modding/provider_mount.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/fs/source_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/dev_command_registry.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/replay.hpp>
#include <engine/sim/runtime.hpp>

#include "../profile_cards.hpp"
#include "options.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>

#if !defined(ENGINE_SANITIZER_ALLOCATOR)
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
namespace fs = std::filesystem;
using headless::HostOptions;

constexpr u64 kDummyPipelineHash = 0x1234ULL;
constexpr u32 kSmokeHeightfieldDim = 16;
constexpr f32 kSmokeBodySpawnXZ = 4.0f;
constexpr u32 kSmokeDrawVertexCount = 3;
constexpr u32 kMaxUnboundedReplayTicks = 360000u;
constexpr u64 kFlightSnapshotInterval = 300u;
constexpr u32 kMaxSubstepLatchTicks = 4u;
constexpr int kExitFormatCheckFailed = 3;
constexpr int kExitModLoadFailed = 4;
constexpr int kExitGameLoadFailed = 5;
constexpr int kExitZeroAllocFailed = 6;
constexpr int kExitGoldenDivergence = 7;
constexpr int kExitReplayFailed = 8;

struct HeadlessReplayContext {
    sim::ReplayPlayer player{};
    sim::ReplayRecorder recorder{};
    core::FlightRecorder flight{};
    std::vector<Str> golden_lines{};
    u64 golden_compared = 0u;
    bool record_enabled = false;
    bool flight_enabled = false;
    bool golden_failed = false;
    bool replay_failed = false;

    // 60Hz/30Hz sub-step edge latch so 1-tick replay pulses are never dropped.
    u32 latch_held = 0u;
    u32 latch_pressed = 0u;
    u64 latch_start_sim_tick = 0u;
    u32 latch_host_ticks = 0u;
    u64 last_sim_tick = 0u;

    void ApplyInput(sim::InputSnapshot& input, const sim::CanonicalInputFrame& frame) {
        input = {};
        input.held_mask = frame.held_mask | latch_held;
        input.pressed_mask = frame.pressed_edges | latch_pressed;
        input.move_x = sim::CanonicalInputFrame::DequantizeAxis(frame.move_x);
        input.move_y = sim::CanonicalInputFrame::DequantizeAxis(frame.move_y);

        if (input.pressed_mask != 0u) {
            if (latch_pressed == 0u) {
                latch_start_sim_tick = last_sim_tick;
                latch_host_ticks = 0u;
            }
            latch_held = input.held_mask;
            latch_pressed = input.pressed_mask;
        }
        if (record_enabled) {
            sim::CanonicalInputFrame rec = frame;
            rec.held_mask = input.held_mask;
            rec.pressed_edges = input.pressed_mask;
            recorder.RecordTick(rec);
        }
        if (flight_enabled) {
            flight.RecordFrame(frame.tick, input.held_mask, input.pressed_mask, frame.move_x, frame.move_y,
                               frame.cam_yaw, frame.cam_pitch);
        }
    }

    void AdvanceLatch(Opt<u64> sim_tick) {
        if (sim_tick) last_sim_tick = *sim_tick;
        if ((sim_tick && *sim_tick > latch_start_sim_tick) || ++latch_host_ticks >= kMaxSubstepLatchTicks) {
            latch_held = 0u;
            latch_pressed = 0u;
        }
    }
};

Expected<std::vector<byte>, Str> ReadBinaryFile(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return std::unexpected(Str{"cannot open file: "} + core::PathToUtf8(path));
    const auto sz = ifs.tellg();
    if (sz < 0) return std::unexpected(Str{"cannot determine size: "} + core::PathToUtf8(path));
    std::vector<byte> buf(static_cast<usize>(sz));
    ifs.seekg(0);
    if (!buf.empty() && !ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
        return std::unexpected(Str{"failed reading file: "} + core::PathToUtf8(path));
    }
    return buf;
}

Expected<Str, Str> ReadTextFile(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return std::unexpected(Str{"cannot open text file: "} + core::PathToUtf8(path));
    return Str((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

bool WriteBinaryFile(const fs::path& path, ByteSpan bytes) {
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    if (!bytes.empty()) {
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    return static_cast<bool>(ofs);
}

Expected<std::vector<byte>, Str> CaptureObsvSnapshot(const sim::GameHost& game_host) {
    if (!game_host.IsLoaded()) return std::unexpected(Str{"no active game module"});
    u32 schema = 1u;
    std::vector<byte> raw{};
    if (!game_host.SaveModuleState(schema, raw) || raw.empty()) {
        return std::unexpected(Str{"game module does not support state snapshot"});
    }
    auto compressed = io::ZstdCompress(ByteSpan{raw.data(), raw.size()});
    if (!compressed) return std::unexpected(Str{"zstd compression failed"});
    io::SaveArchive archive{};
    archive.profile_id = "snapshot";
    io::SaveSlotRecord slot{};
    slot.id = "snapshot";
    slot.title = "Headless Snapshot";
    slot.format_version = schema;
    slot.payload = std::move(*compressed);
    archive.UpsertSlot(std::move(slot));
    auto encoded = io::EncodeSaveArchive(archive);
    if (!encoded) return std::unexpected(Str{"save archive encoding failed"});
    return *encoded;
}

bool RestoreSnapshotBytes(sim::GameHost& game_host, ByteSpan bytes, Str& out_err) {
    if (!game_host.IsLoaded()) {
        out_err = "no active game module";
        return false;
    }
    const u32 schema = game_host.ModuleApi() != nullptr ? game_host.ModuleApi()->state_schema_version : 1u;
    if (bytes.size() >= io::kSaveArchiveMagic.size() &&
        std::memcmp(bytes.data(), io::kSaveArchiveMagic.data(), io::kSaveArchiveMagic.size()) == 0) {
        auto decoded = io::DecodeSaveArchive(bytes);
        if (!decoded || decoded->slots.empty()) {
            out_err = "invalid .obsv archive";
            return false;
        }
        const auto& slot = decoded->slots.front();
        std::vector<byte> decomp;
        const auto payload = io::DecodeStatePayload(slot.payload, decomp);
        if (!payload) {
            out_err = "invalid compressed snapshot payload";
            return false;
        }
        if (game_host.RestoreModuleState(schema, *payload)) return true;
        if (slot.format_version != schema && game_host.RestoreModuleState(slot.format_version, *payload)) return true;
        out_err = "game module rejected .obsv snapshot";
        return false;
    }
    if (game_host.RestoreModuleState(schema, bytes)) return true;
    out_err = "game module rejected snapshot/save payload";
    return false;
}

Opt<u64> QuerySimTick(const sim::GameHost& game_host, const sim::HostBridge& bridge) {
    if (const auto c = bridge.frame.Counter("ticks"); c.has_value()) return static_cast<u64>(*c);
    if (!game_host.IsLoaded()) return std::nullopt;
    Opt<u64> tick;
    (void)game_host.VisitDomainJson("world", [&](StrView json) {
        const auto field = sim::ExtractOracleJsonField(json, "ticks");
        if (!field) return;
        u64 parsed = 0u;
        const auto [ptr, ec] = std::from_chars(field->data(), field->data() + field->size(), parsed);
        if (ec == std::errc{} && ptr == field->data() + field->size()) tick = parsed;
    });
    return tick;
}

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

Str BuildOracleTraceLine(u32 tick, sim::GameHost& game_host, const sim::PhysicsWorld* physics, u32 body_id, u64 seed) {
    if (game_host.IsLoaded()) {
        Str oracle_json{};
        if (!game_host.QueryDomainJson("oracle", oracle_json) || oracle_json.size() < 2u ||
            oracle_json.front() != '{' || oracle_json.back() != '}') {
            throw std::runtime_error("oracle trace query failed for loaded game module at tick " +
                                     std::to_string(tick));
        }
        Str out = "{\"tick\":";
        AppendInt(out, tick);
        out += R"(,"provenance":"game_module","fallback":false,)";
        out += oracle_json.substr(1u);
        return out;
    }
    const auto* body = physics ? physics->Character(body_id) : nullptr;
    Str out = "{\"tick\":";
    AppendInt(out, tick);
    out += R"(,"provenance":"headless_fallback","fallback":true,"rng":)";
    AppendInt(out, seed ^ u64{tick});
    out += ",\"physics_hash\":";
    AppendInt(out, physics ? physics->StateHash() : 0u);
    out += ",\"body_y\":";
    AppendFloat(out, body ? body->position.y : 0.0f);
    out += '}';
    return out;
}

void DumpHeadlessCrashBundle(const HostOptions& opts, const HeadlessReplayContext& replay, StrView reason) {
    Str crash_dir = opts.crash_dir;
    if (crash_dir.empty()) crash_dir = core::PathToUtf8(core::PathFromUtf8(opts.save_dir) / "reports");
    core::CrashReportInput in{};
    in.app_name = opts.executable_name;
    in.executable_name = opts.executable_name;
    in.platform = "headless";
    in.summary_title = "Headless runtime fault";
    in.reason = Str{reason};
    in.raw_log = replay.flight.TailLog();
    in.rng_seed = replay.flight.RngSeed();
    in.last_tick = replay.flight.LastTick();
    in.replay_input_script = replay.flight.FormatInputScript(opts.executable_name + "-replay-v1", true);
    u64 snap_tick = 0u;
    const ByteSpan snap = replay.flight.ActiveSnapshot(snap_tick);
    in.snapshot_tick = snap_tick;
    in.snapshot_bytes.assign(snap.begin(), snap.end());
    in.emit_repro_directory = true;
    if (auto res = core::CreateCrashBundle(crash_dir, in); res.has_value()) {
        core::toml::Table ctx;
        if (opts.pack_paths.size() == 1u) {
            ctx.Set("pack", core::toml::Value{opts.pack_paths.front()});
        } else {
            core::toml::Array paths;
            for (const auto& path : opts.pack_paths) paths.push_back({path});
            ctx.Set("packs", core::toml::Value{std::move(paths)});
        }
        if (!opts.game_lib.empty()) ctx.Set("game", core::toml::Value{opts.game_lib});
        if (!opts.disc_source.empty()) ctx.Set("disc", core::toml::Value{opts.disc_source});
        ctx.Set("vanilla", core::toml::Value{opts.vanilla});
        const Str ctx_toml = core::toml::Serialize(ctx);
        (void)WriteBinaryFile(core::PathFromUtf8(res->bundle_dir) / "launch_context.toml",
                              ByteSpan{reinterpret_cast<const byte*>(ctx_toml.data()), ctx_toml.size()});
        std::cerr << "headless: crash bundle: " << res->bundle_dir << "\nheadless: replay: " << res->replay_command
                  << '\n';
    }
}

bool RunReplayCommands(const sim::GameHost& host, Span<const sim::ReplayStatement> issued, u32 tick, Str& reply) {
    constexpr StrView kGamePrefix = "game ";
    for (const auto& statement : issued) {
        const auto text = statement.Command();
        if (!text) continue;
        StrView command = *text;
        if (command.starts_with(kGamePrefix)) command.remove_prefix(kGamePrefix.size());
        if (!host.ExecDevCommand(command, reply)) {
            std::cerr << "headless: replay command failed at tick " << tick << ": " << command << '\n';
            return false;
        }
        auto result = sim::ParseDevEnvelope(reply);
        if (!result) {
            result = sim::DevCommandResult::FromText(std::move(reply));
            reply = std::move(result->message);
        }
        if (!result->ok) {
            std::cerr << "headless: replay command failed at tick " << tick << ": " << command << ": " << result->error
                      << '\n';
            return false;
        }
    }
    return true;
}

u64 RunTickLoop(sim::SimRuntime& world, sim::GameHost& game_host, rhi::Device& rhi_device, rhi::PipelineHandle pso,
                const HostOptions& opts, u32 body_id, std::ofstream* oracle_out, std::ofstream* digest_out,
                HeadlessReplayContext& replay, u32& out_executed_ticks) {
    constexpr f64 kDt = 1.0 / 60.0;
    [[maybe_unused]] constexpr u32 kWarmupTicks = 10;

    const bool replay_active = replay.player.Active();
    const bool need_oracle_line = (oracle_out != nullptr) || (digest_out != nullptr) || !replay.golden_lines.empty();
    const u32 tick_limit = (replay_active && !opts.ticks_explicit) ? kMaxUnboundedReplayTicks : opts.ticks;

    auto& bridge = world.Bridge();
    out_executed_ticks = 0u;
    Str mode;
    Str area;
    Str command_reply;
    if (std::ranges::any_of(replay.player.Script().statements,
                            [](const auto& stmt) { return stmt.Command().has_value(); })) {
        command_reply.reserve(sim::GameHost::kMaxDevCommandReplyBytes);
    }
    const auto observe = [&] {
        sim::QueryLiveReplayWorld(&game_host, bridge, mode, area);
        return sim::ReplayWorldView{out_executed_ticks, mode, area, bridge.frame.status_banner, &game_host};
    };

    for (u32 tick = 0; tick < tick_limit; ++tick) {
#if !defined(ENGINE_SANITIZER_ALLOCATOR)
        if (opts.verify_zero_alloc && tick == kWarmupTicks) {
            g_steady_alloc_count.store(0, std::memory_order_relaxed);
            g_count_steady_allocs = true;
        }
#endif
        sim::CanonicalInputFrame canonical{};
        canonical.tick = tick;
        if (replay_active) {
            const auto act = replay.player.StepTickView(observe());
            if (act.failed || act.finished) break;
            if (!RunReplayCommands(game_host, act.issued, tick, command_reply)) {
                replay.replay_failed = true;
                break;
            }
            canonical = act.input;
        }

        if (replay_active || replay.record_enabled || replay.flight_enabled) replay.ApplyInput(bridge.input, canonical);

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
        bridge.frame.DiscardUnmixedAudio();
        ++out_executed_ticks;

        if (replay.latch_pressed != 0u) replay.AdvanceLatch(QuerySimTick(game_host, bridge));

        if (replay.flight_enabled && tick > 0u && (tick % kFlightSnapshotInterval) == 0u) {
            if (auto snap = CaptureObsvSnapshot(game_host); snap.has_value()) {
                replay.flight.PublishSnapshot(tick, ByteSpan{snap->data(), snap->size()});
            }
        }

        if (need_oracle_line) {
            const Str line = BuildOracleTraceLine(tick, game_host, physics, body_id, opts.seed);
            if (oracle_out != nullptr && oracle_out->good()) *oracle_out << line << '\n';
            if (digest_out != nullptr && digest_out->good()) *digest_out << line << '\n';
            if (!replay.golden_lines.empty() && !replay.golden_failed) {
                if (tick < replay.golden_lines.size()) {
                    sim::GoldenDiffResult diff{};
                    if (!sim::CompareGoldenDigestLine(tick, replay.golden_lines[tick], line, diff)) {
                        std::cerr << "headless: " << diff.summary << '\n';
                        replay.golden_failed = true;
                        break;
                    }
                    ++replay.golden_compared;
                } else {
                    std::cerr << "headless: golden divergence at tick " << tick << ": exceeded expected "
                              << replay.golden_lines.size() << " ticks\n";
                    replay.golden_failed = true;
                    break;
                }
            }
        }
    }

    if (replay_active && !replay.replay_failed && !replay.golden_failed) {
        replay.player.Finish(observe());
        if (replay.player.Failed()) {
            std::cerr << "headless: replay failed: " << replay.player.FailureReason() << '\n';
            replay.replay_failed = true;
        }
    }

#if !defined(ENGINE_SANITIZER_ALLOCATOR)
    g_count_steady_allocs = false;
    return g_steady_alloc_count.load(std::memory_order_relaxed);
#else
    return 0;
#endif
}

constexpr StrView PackKindLabel(modding::PackKind kind) {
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

void PrintTelemetry(const modding::PackManifest& pack, const HostOptions& opts, usize prototypes,
                    const sim::PhysicsWorld* physics, u32 body_id, u64 steady_allocs, u32 executed_ticks) {
    const auto* final_body = physics ? physics->Character(body_id) : nullptr;
    std::cout << "headless_telemetry"
              << " pack_id=" << pack.id << " pack_type=" << PackKindLabel(pack.kind) << " precision=" << opts.precision
              << " ticks=" << executed_ticks << " prototypes=" << prototypes
              << " physics_hash=" << (physics ? physics->StateHash() : 0u)
              << " body_y=" << (final_body ? final_body->position.y : 0.0f)
              << " rhi_backend=" << static_cast<u32>(rhi::Device::Backend()) << " steady_state_allocs=" << steady_allocs
              << '\n';
}

Opt<modding::StagedMountStack> StageAndPublishHeadlessMounts(io::AsyncVFS& vfs, const HostOptions& opts) {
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
        inputs.push_back({modding::MountLayerKind::Provider, Str{"provider:"} + Str{lib}, std::move(*mounted)});
    }

    if (!opts.disc_source.empty()) {
        auto source = platform::MakeSourceMount(core::PathFromUtf8(opts.disc_source));
        if (!source) {
            std::cerr << "headless: failed to mount disc: " << io::VfsErrorName(source.error()) << '\n';
            return std::nullopt;
        }
        auto prefixed = modding::MakePrefixedMount("disc", std::move(*source));
        inputs.push_back({modding::MountLayerKind::Provider, "provider:source-disc", std::move(prefixed)});
    }

    for (const auto& path : modding::FilterSupersededLegacyArchives(opts.pack_paths)) {
        const auto fs_path = core::PathFromUtf8(path);
        std::error_code ec;
        auto mount = fs::is_directory(fs_path, ec) ? platform::MakeDirectoryMount(fs_path)
                                                   : platform::MakeZipMount(fs_path, platform::ZipLimits::ModArchive());
        if (!mount) {
            std::cerr << "headless: failed to mount pack " << path << ": " << io::VfsErrorName(mount.error()) << '\n';
            return std::nullopt;
        }
        inputs.push_back({modding::MountLayerKind::DeclaredPack, path, std::move(*mount)});
    }

    auto staged = modding::PackPlanner::StageMountStack(inputs, modding::SemVer{1, 0, 0}, true);
    if (!staged) {
        std::cerr << "headless: pack staging failed for '" << staged.error().pack_id << "': " << staged.error().detail
                  << '\n';
        return std::nullopt;
    }
    (void)modding::PackPlanner::PublishMountStack(vfs, *staged);

    return std::move(*staged);
}

bool LoadHeadlessGameModule(sim::SimRuntime& world, sim::GameHost& game_host, io::AsyncVFS& vfs,
                            const HostOptions& opts, const modding::StagedMountStack& staged) {
    if (opts.game_lib.empty()) return true;
    auto scripts = modding::PrepareScriptPacks(staged, !opts.vanilla && opts.launch_policy.allow_scripts);
    if (!scripts) {
        std::cerr << "headless: " << scripts.error() << '\n';
        return false;
    }
    game_host.SetPackVfs(modding::PublishPackOrderMounts(vfs, *scripts));
    auto& bridge = world.Bridge();
    bridge.width = bridge.height = 0;
    if (!opts.save_dir.empty()) bridge.profile_dir = opts.save_dir;
    bridge.perf.vanilla_mode = opts.vanilla;
    if (opts.vanilla) {
        bridge.perf.mod_live_reload = false;
    } else {
        using core::operator""_id;
        bridge.reload_options.emplace_back("precision"_id, opts.precision == "modern" ? 1 : 0);
    }
    sim::BindBridgeVfs(bridge, vfs);
    if (!game_host.LoadDynamic(opts.game_lib, nullptr, false)) {
        std::cerr << "headless: failed to load game module: " << opts.game_lib << '\n';
        return false;
    }
    sim::ApplyRuntimeCliOverrides(game_host, opts);
    return true;
}

bool InitializeHeadlessReplay(const HostOptions& opts, sim::GameHost& game_host, HeadlessReplayContext& replay) {
    replay.record_enabled = !opts.record_input.empty();
    replay.flight_enabled = !opts.crash_dir.empty() || !opts.replay_crash_dir.empty();
    replay.flight.SetRngSeed(opts.seed);

    for (const auto load_path :
         {hosts::ProfileCards::SnapshotSave(opts.load_save), core::StrView{opts.load_snapshot}}) {
        if (load_path.empty()) continue;
        auto bytes = ReadBinaryFile(core::PathFromUtf8(load_path));
        if (!bytes) {
            std::cerr << "headless: " << bytes.error() << '\n';
            return false;
        }
        if (game_host.IsLoaded()) {
            Str err;
            if (!RestoreSnapshotBytes(game_host, ByteSpan{bytes->data(), bytes->size()}, err)) {
                std::cerr << "headless: failed to load " << load_path << ": " << err << '\n';
                return false;
            }
        }
    }

    if (!opts.input_script.empty()) {
        const fs::path script_path = core::PathFromUtf8(opts.input_script);
        auto text = ReadTextFile(script_path);
        if (!text) {
            std::cerr << "headless: " << text.error() << '\n';
            return false;
        }
        const fs::path base_dir = script_path.parent_path();
        sim::ReplayIncludeResolver resolver = [base_dir](StrView inc) -> Opt<Str> {
            if (auto t = ReadTextFile(base_dir / core::PathFromUtf8(inc)); t.has_value()) return *t;
            if (auto t = ReadTextFile(base_dir / core::PathFromUtf8(Str{inc} + ".txt")); t.has_value()) return *t;
            return std::nullopt;
        };
        auto parsed = sim::ParseReplayScript(*text, resolver);
        if (!parsed) {
            std::cerr << "headless: invalid replay script: " << parsed.error() << '\n';
            return false;
        }
        replay.player.Reset(std::move(*parsed));
    }

    if (!opts.compare_golden.empty()) {
        auto golden = ReadTextFile(core::PathFromUtf8(opts.compare_golden));
        if (!golden) {
            std::cerr << "headless: " << golden.error() << '\n';
            return false;
        }
        usize pos = 0u;
        while (pos < golden->size()) {
            const usize nl = golden->find('\n', pos);
            StrView line = nl == Str::npos ? StrView{*golden}.substr(pos) : StrView{*golden}.substr(pos, nl - pos);
            while (!line.empty() && IsAsciiSpace(line.front())) line.remove_prefix(1u);
            while (!line.empty() && IsAsciiSpace(line.back())) line.remove_suffix(1u);
            if (!line.empty()) replay.golden_lines.emplace_back(line);
            if (nl == Str::npos) break;
            pos = nl + 1u;
        }
    }

    if (replay.flight_enabled && game_host.IsLoaded()) {
        if (auto snap = CaptureObsvSnapshot(game_host); snap.has_value()) {
            replay.flight.PublishSnapshot(0u, ByteSpan{snap->data(), snap->size()});
        }
    }
    return true;
}

int RunHeadlessHost(const HostOptions& opts) {
    core::JobSystem jobs(2);
    io::AsyncVFS vfs(jobs);
    const auto staged = StageAndPublishHeadlessMounts(vfs, opts);
    if (!staged) return 2;
    const auto primary = std::ranges::find_if(staged->entries, &modding::StagedMountEntry::AllowsScripts);
    if (primary == staged->entries.end() || !primary->manifest) {
        std::cerr << "headless: no active pack remained after staging\n";
        return 2;
    }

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
    world.Bridge().collect_ui_commands = false;
    const u32 body_id = ConfigureGameWorld(world, opts.physics);

    Opt<sim::LuauHost> luau;
    sim::GameHost game_host(world, &jobs, &assets, &core::GlobalInterner(), &rng);
    const auto cards = hosts::ProfileCards::Bind(game_host, opts.save_dir, opts.mcr_file, opts.load_save);
    if (!LoadHeadlessGameModule(world, game_host, vfs, opts, *staged)) return kExitGameLoadFailed;
    // A module with mod support owns its VM and bindings. Standalone and older modules use the host VM.
    const bool host_scripts =
        !opts.vanilla && opts.launch_policy.allow_scripts && !contract::ModuleSupportsReloadMods(game_host.ModuleApi());
    if (host_scripts && !headless::LoadHostScripts(*staged, luau.emplace(world))) return kExitModLoadFailed;

    HeadlessReplayContext replay{};
    if (!InitializeHeadlessReplay(opts, game_host, replay)) return 2;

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
    std::ofstream digest_stream{};
    std::ofstream* digest_ptr = nullptr;
    if (!opts.digest_log.empty()) {
        digest_stream.open(core::PathFromUtf8(opts.digest_log), std::ios::binary | std::ios::trunc);
        if (!digest_stream.good()) {
            std::cerr << "headless: failed to open --digest-log path: " << opts.digest_log << '\n';
            return 2;
        }
        digest_ptr = &digest_stream;
    }

    if (cards) cards->CommitImport();
    u32 executed_ticks = 0u;
    u64 steady_allocs = 0u;
    try {
        steady_allocs = RunTickLoop(world, game_host, rhi_device, pso, opts, body_id, oracle_ptr, digest_ptr, replay,
                                    executed_ticks);
    } catch (const std::exception& ex) {
        if (replay.flight_enabled) DumpHeadlessCrashBundle(opts, replay, ex.what());
        throw;
    }

    if (oracle_ptr != nullptr) oracle_stream.flush();
    if (digest_ptr != nullptr) digest_stream.flush();

    if (!opts.save_snapshot.empty() && game_host.IsLoaded()) {
        if (auto snap = CaptureObsvSnapshot(game_host); snap.has_value()) {
            if (!WriteBinaryFile(core::PathFromUtf8(opts.save_snapshot), ByteSpan{snap->data(), snap->size()})) {
                std::cerr << "headless: failed writing --save-snapshot: " << opts.save_snapshot << '\n';
                return 1;
            }
        } else {
            std::cerr << "headless: --save-snapshot failed: " << snap.error() << '\n';
            return 1;
        }
    }

    if (replay.record_enabled) {
        const Str script = replay.recorder.FormatScript(opts.executable_name + "-replay-v1");
        if (!WriteBinaryFile(core::PathFromUtf8(opts.record_input),
                             ByteSpan{reinterpret_cast<const byte*>(script.data()), script.size()})) {
            std::cerr << "headless: failed writing --record-input: " << opts.record_input << '\n';
            return 1;
        }
    }

    if (game_host.IsLoaded()) game_host.Unload();
    PrintTelemetry(*primary->manifest, opts, luau ? luau->Prototypes().TotalCount() : 0u,
                   FindPhysics(world, opts.physics), body_id, steady_allocs, executed_ticks);

    if (replay.replay_failed) return kExitReplayFailed;
    if (replay.golden_failed) return kExitGoldenDivergence;
    if (!replay.golden_lines.empty() && replay.golden_compared < replay.golden_lines.size()) {
        std::cerr << "headless: golden divergence at tick " << replay.golden_compared << ": expected "
                  << replay.golden_lines.size() << " ticks, ran " << replay.golden_compared << '\n';
        return kExitGoldenDivergence;
    }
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
