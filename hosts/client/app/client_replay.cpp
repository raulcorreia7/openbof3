// Replay session lifecycle, snapshot/save archive I/O, input script stepping, and sub-step latch.
#include <engine/core/save/archive.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include "../../profile_cards.hpp"
#include "client.hpp"
#include "client_replay_internal.hpp"
#include "options.hpp"

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <cstring>
#include <format>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace client {

// Defined in client_audio_sync.cpp to tear down per-client PCM synthesis before adapter unload.
void ShutdownClientPcmCapture(const Client& client) noexcept;
// Implemented in client_oracle.cpp.
[[nodiscard]] bool SyncClientBridgeHudFromHost(const sim::GameHost& host, sim::HostBridge& bridge);

namespace {

using namespace core;
using namespace replay_detail;
namespace fs = std::filesystem;

constexpr u32 kMaxSubstepLatchHostTicks = 2u;
constexpr u32 kDefaultModuleSchema = 1u;

struct GlobalReplayRegistry {
    std::mutex mutex{};
    ankerl::unordered_dense::map<const Client*, std::unique_ptr<ClientReplaySession>> sessions{};
    Str executable_name{"host_desktop"};
    std::atomic<int> exit_code{0};
};

GlobalReplayRegistry& Registry() {
    static GlobalReplayRegistry reg{};
    return reg;
}

[[nodiscard]] bool RestoreSnapshotBytes(sim::GameHost& host, ByteSpan raw_file, Str& out_err) {
    if (!host.IsLoaded()) {
        out_err = "no active game module";
        return false;
    }
    const u32 module_schema =
        host.ModuleApi() != nullptr ? host.ModuleApi()->state_schema_version : kDefaultModuleSchema;

    if (raw_file.size() >= io::kSaveArchiveMagic.size() &&
        std::memcmp(raw_file.data(), io::kSaveArchiveMagic.data(), io::kSaveArchiveMagic.size()) == 0) {
        auto decoded = io::DecodeSaveArchive(raw_file);
        if (!decoded || decoded->slots.empty()) {
            out_err = "invalid .obsv archive";
            return false;
        }
        const auto& slot = decoded->slots.front();
        std::vector<byte> payload_owned;
        const auto payload = io::DecodeStatePayload(slot.payload, payload_owned);
        if (!payload) {
            out_err = "invalid compressed snapshot payload";
            return false;
        }
        if (host.RestoreModuleState(module_schema, *payload)) return true;
        if (slot.format_version != module_schema && host.RestoreModuleState(slot.format_version, *payload)) {
            return true;
        }
        out_err = "game module rejected decoded .obsv snapshot";
        return false;
    }

    if (host.RestoreModuleState(module_schema, raw_file)) return true;
    out_err = "game module rejected raw snapshot/save bytes";
    return false;
}

[[nodiscard]] Str NormalizeReplayDevCommand(StrView raw) {
    while (!raw.empty() && IsAsciiSpace(raw.front())) raw.remove_prefix(1u);
    if (raw.starts_with("game ") || raw == "rewind" || raw.starts_with("rewind ") || raw == "vfx_validate" ||
        raw == "qa_attest" || raw == "reload_shaders") {
        return Str{raw};
    }
    return "game " + Str{raw};
}

} // namespace

namespace replay_detail {

ClientReplaySession* FindReplaySession(const Client& client) {
    std::scoped_lock lock{Registry().mutex};
    const auto it = Registry().sessions.find(&client);
    return it != Registry().sessions.end() ? it->second.get() : nullptr;
}

Str ReplayExecutableName() {
    std::scoped_lock lock{Registry().mutex};
    return Registry().executable_name;
}

void SetReplayExecutableName(StrView name) {
    if (name.empty()) return;
    std::scoped_lock lock{Registry().mutex};
    Registry().executable_name.assign(name);
}

void SetReplayExitCode(int code) noexcept {
    Registry().exit_code.store(code, std::memory_order_release);
}

Expected<std::vector<byte>, Str> ReadBinaryHostFile(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return std::unexpected(Str{"cannot open file: "} + PathToUtf8(path));
    const auto sz = ifs.tellg();
    if (sz < 0) return std::unexpected(Str{"cannot read file size: "} + PathToUtf8(path));
    std::vector<byte> data(static_cast<usize>(sz));
    ifs.seekg(0);
    if (!data.empty() && !ifs.read(reinterpret_cast<char*>(data.data()), sz)) {
        return std::unexpected(Str{"failed reading file: "} + PathToUtf8(path));
    }
    return data;
}

Expected<Str, Str> ReadTextHostFile(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return std::unexpected(Str{"cannot open text file: "} + PathToUtf8(path));
    return Str((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

bool WriteBinaryHostFile(const fs::path& path, ByteSpan bytes) {
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    if (!bytes.empty()) {
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    return static_cast<bool>(ofs);
}

bool WriteTextHostFile(const fs::path& path, StrView text) {
    return WriteBinaryHostFile(path, ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()});
}

Expected<std::vector<byte>, Str> CaptureObsvSnapshotBytes(const sim::GameHost& host) {
    if (!host.IsLoaded()) return std::unexpected(Str{"no active game module"});
    u32 schema = kDefaultModuleSchema;
    std::vector<byte> raw{};
    if (!host.SaveModuleState(schema, raw) || raw.empty()) {
        return std::unexpected(Str{"Cannot save here. Wait for a safe point and try again."});
    }
    auto compressed = io::ZstdCompress(ByteSpan{raw.data(), raw.size()});
    if (!compressed) return std::unexpected(Str{"failed to compress snapshot payload"});
    io::SaveArchive archive{};
    archive.profile_id = "snapshot";
    io::SaveSlotRecord slot{};
    slot.id = "snapshot";
    slot.title = "Runtime Snapshot";
    slot.format_version = schema;
    slot.payload = std::move(*compressed);
    archive.UpsertSlot(std::move(slot));
    auto encoded = io::EncodeSaveArchive(archive);
    if (!encoded) return std::unexpected(Str{"failed to encode snapshot archive"});
    return *encoded;
}

} // namespace replay_detail

void Client::QuickSnapshot(bool load) {
    const auto slot = m_session.quick_slot;
    const auto path = PathFromUtf8(m_sim.options.profile) / std::format("quick-{}.obsv", slot);
    if (!load) {
        const auto saved = CaptureObsvSnapshotBytes(m_sim.host);
        if (!saved) {
            Notify(saved.error());
            return;
        }
        try {
            platform::ReplaceFile(path, {reinterpret_cast<const char*>(saved->data()), saved->size()});
        } catch (const std::exception& e) {
            Notify(std::format("Quick save failed: {}", e.what()));
            return;
        }
        Notify(std::format("Saved slot {}", slot));
        return;
    }
    const auto saved = ReadBinaryHostFile(path);
    if (!saved) {
        Notify(std::format("Cannot read slot {}", slot));
        return;
    }
    Str err;
    if (!RestoreSnapshotBytes(m_sim.host, *saved, err)) {
        Notify(std::move(err));
        return;
    }
    m_sim.rewind.InvalidateHistory();
    ResetFrameAfterRewind();
    Notify(std::format("Loaded slot {}", slot));
}

int TakeClientReplayExitCode() noexcept {
    return Registry().exit_code.exchange(0, std::memory_order_acq_rel);
}

void OpenClientReplay(Client& client, const Options& options, sim::GameHost& host, sim::HostBridge& bridge,
                      core::RNGHub& rng) {
    auto session = std::make_unique<ClientReplaySession>();
    session->client = &client;
    session->host = &host;
    session->profile_dir = options.profile;
    session->crash_dir =
        !options.crash_dir.empty() ? options.crash_dir : PathToUtf8(PathFromUtf8(options.profile) / "reports");
    session->disc = options.disc;
    session->disc_url = options.disc_url;
    session->vfs_url = options.vfs_url;
    session->game = options.game;
    session->adapter = options.adapter;
    session->lang = options.vanilla ? Str{} : options.lang;
    session->packs = options.packs;
    session->standalone = options.standalone;
    session->vanilla = options.vanilla;
    session->record_input_path = options.record_input;
    session->save_snapshot_path = options.save_snapshot;
    session->max_frames = options.max_frames;

    ApplyCrashBundleRngSeed(options, rng);
    for (const auto load_path :
         {hosts::ProfileCards::SnapshotSave(options.load_save), core::StrView{options.load_snapshot}}) {
        if (load_path.empty()) continue;
        auto bytes = ReadBinaryHostFile(PathFromUtf8(load_path));
        if (!bytes) throw std::runtime_error("cannot read save/snapshot: " + bytes.error());
        Str err;
        if (!RestoreSnapshotBytes(host, ByteSpan{bytes->data(), bytes->size()}, err)) {
            throw std::runtime_error(std::format("failed to load {}: {}", load_path, err));
        }
    }

    if (!options.input_script.empty()) {
        const fs::path script_path = PathFromUtf8(options.input_script);
        auto script_text = ReadTextHostFile(script_path);
        if (!script_text) throw std::runtime_error("cannot read --input script: " + script_text.error());
        const fs::path base_dir = script_path.parent_path();
        sim::ReplayIncludeResolver resolver = [base_dir](StrView inc) -> Opt<Str> {
            const fs::path exact = base_dir / PathFromUtf8(inc);
            if (auto txt = ReadTextHostFile(exact); txt.has_value()) return *txt;
            const fs::path with_ext = base_dir / PathFromUtf8(Str{inc} + ".txt");
            if (auto txt = ReadTextHostFile(with_ext); txt.has_value()) return *txt;
            return std::nullopt;
        };
        auto parsed = sim::ParseReplayScript(*script_text, resolver);
        if (!parsed) throw std::runtime_error("invalid replay script " + options.input_script + ": " + parsed.error());
        session->player.Reset(std::move(*parsed));
    }

    OpenOracleStreams(*session, options);
    (void)SyncClientBridgeHudFromHost(host, bridge);
    AttachCrashSession(*session, rng);
    SetReplayExitCode(0);

    std::scoped_lock lock{Registry().mutex};
    Registry().sessions.insert_or_assign(&client, std::move(session));
}

void CloseClientReplay(Client& client, const Options&, sim::GameHost& host, sim::HostBridge&) {
    ShutdownClientPcmCapture(client);

    std::unique_ptr<ClientReplaySession> owned{};
    {
        std::scoped_lock lock{Registry().mutex};
        if (const auto it = Registry().sessions.find(&client); it != Registry().sessions.end()) {
            owned = std::move(it->second);
            Registry().sessions.erase(it);
        }
    }
    if (!owned) return;

    DetachCrashSession(*owned);

    if (!owned->save_snapshot_path.empty() && host.IsLoaded()) {
        if (auto snap = CaptureObsvSnapshotBytes(host); snap.has_value()) {
            if (!WriteBinaryHostFile(PathFromUtf8(owned->save_snapshot_path), ByteSpan{snap->data(), snap->size()})) {
                std::cerr << "replay: failed writing --save-snapshot: " << owned->save_snapshot_path << '\n';
                SetReplayExitCode(1);
            }
        } else {
            std::cerr << "replay: --save-snapshot failed: " << snap.error() << '\n';
            SetReplayExitCode(1);
        }
    }

    if (!owned->record_input_path.empty()) {
        const Str header_tag = ReplayExecutableName() + "-replay-v1";
        if (!WriteTextHostFile(PathFromUtf8(owned->record_input_path), owned->recorder.FormatScript(header_tag))) {
            std::cerr << "replay: failed writing --record-input: " << owned->record_input_path << '\n';
            SetReplayExitCode(1);
        }
    }

    CloseOracleStreams(*owned);
    if (owned->player.Failed()) {
        std::cerr << "replay failed: " << owned->player.FailureReason() << '\n';
        SetReplayExitCode(1);
    }
}

void FailClientReplay(const Client& client, StrView reason) {
    auto* session = FindReplaySession(client);
    if (session == nullptr || !session->player.Active()) return;
    std::cerr << "replay failed at tick " << session->host_tick << ": " << reason << '\n';
    SetReplayExitCode(1);
    session->stop_requested = true;
}

void FinishClientRoute(const Client& client, const sim::HostBridge& bridge) {
    auto* session = FindReplaySession(client);
    if (!session || session->stop_requested || !session->player.Active() || session->player.Finished()) return;
    if (!session->pending_commands.empty()) {
        FailClientReplay(client, "stopped with queued commands");
        return;
    }
    Str mode;
    Str area;
    sim::QueryLiveReplayWorld(session->host, bridge, mode, area);
    session->player.Finish({session->host_tick, mode, area, bridge.frame.status_banner, session->host});
}

bool HasActiveClientReplay(const Client& client) noexcept {
    const auto* session = FindReplaySession(client);
    return session != nullptr && session->player.Active();
}

bool ClientReplayReachedFrameLimit(const Client& client) noexcept {
    const auto* session = FindReplaySession(client);
    if (session == nullptr) return false;
    if (session->stop_requested) return true;
    return session->max_frames > 0u && session->host_tick >= static_cast<u64>(session->max_frames);
}

bool HasPendingClientSubstepInput(const Client& client) noexcept {
    const auto* session = FindReplaySession(client);
    return session != nullptr && session->substep_latch.active;
}

bool StepClientReplayCommand(Client& client, const sim::HostBridge& bridge, Command& out_cmd) {
    auto* session = FindReplaySession(client);
    if (session == nullptr || session->stop_requested) return false;

    if (!session->pending_commands.empty()) {
        out_cmd = std::move(session->pending_commands.front());
        session->pending_commands.pop_front();
        return true;
    }
    if (!session->player.Active() || session->player.Finished()) return false;

    Str live_mode;
    Str live_area;
    QueryLiveReplayWorld(session->host, bridge, live_mode, live_area);
    const sim::ReplayWorldView world{
        .tick = session->player.CurrentTick(),
        .mode = live_mode,
        .area = live_area,
        .last_event = bridge.frame.status_banner,
        .host = session->host,
    };
    const sim::ReplayTickAction action = session->player.StepTick(world);
    if (action.failed) {
        std::cerr << "replay failed: " << action.failure_reason << '\n';
        SetReplayExitCode(1);
        session->stop_requested = true;
        return false;
    }
    if (action.finished && action.dev_commands.empty() && action.shots.empty() &&
        action.input.held_mask == sim::HostInputNone && action.input.pressed_edges == sim::HostInputNone) {
        return false;
    }

    for (const Str& dev_cmd : action.dev_commands) {
        Command c{};
        c.frames = 0u;
        c.dev_command = NormalizeReplayDevCommand(dev_cmd);
        session->pending_commands.push_back(std::move(c));
    }

    if (!action.finished || !action.shots.empty() || action.input.held_mask != sim::HostInputNone ||
        action.input.pressed_edges != sim::HostInputNone) {
        Command tick_cmd{};
        tick_cmd.frames = 1u;
        tick_cmd.input.held_mask = action.input.held_mask;
        tick_cmd.input.pressed_mask = action.input.pressed_edges;
        tick_cmd.input.move_x = sim::CanonicalInputFrame::DequantizeAxis(action.input.move_x);
        tick_cmd.input.move_y = sim::CanonicalInputFrame::DequantizeAxis(action.input.move_y);
        if (!action.shots.empty()) tick_cmd.capture = action.shots.front();
        session->pending_commands.push_back(std::move(tick_cmd));
        for (usize i = 1u; i < action.shots.size(); ++i) {
            Command extra_shot{};
            extra_shot.frames = 1u;
            extra_shot.capture = action.shots[i];
            session->pending_commands.push_back(std::move(extra_shot));
        }
    }

    if (session->pending_commands.empty()) return false;
    out_cmd = std::move(session->pending_commands.front());
    session->pending_commands.pop_front();
    return true;
}

void RecordClientReplayInput(const Client& client, const sim::InputSnapshot& input) {
    auto* session = FindReplaySession(client);
    if (session == nullptr) return;

    sim::CanonicalInputFrame canonical{};
    canonical.tick = session->host_tick;
    canonical.held_mask = input.held_mask;
    canonical.pressed_edges = input.pressed_mask;
    canonical.move_x = sim::CanonicalInputFrame::QuantizeAxis(input.move_x);
    canonical.move_y = sim::CanonicalInputFrame::QuantizeAxis(input.move_y);
    canonical.cam_yaw = sim::CanonicalInputFrame::QuantizeAxis(input.look_x);
    canonical.cam_pitch = sim::CanonicalInputFrame::QuantizeAxis(input.look_y);

    if (!session->record_input_path.empty()) {
        session->recorder.RecordTick(canonical);
    }
    RecordCrashFlightInput(*session, canonical);
}

void PrepareClientReplayInput(const Client& client, sim::InputSnapshot& input, const sim::HostBridge& bridge) {
    auto* session = FindReplaySession(client);
    if (session == nullptr) return;

    session->pre_tick_sim_tick.reset();
    session->pending_tick_press = {};
    if (input.pressed_mask == 0u && !session->substep_latch.active) return;

    session->pre_tick_sim_tick = QueryLiveSimTick(session->host, bridge);
    if (input.pressed_mask != 0u) {
        session->pending_tick_press.active = true;
        session->pending_tick_press.held_mask = input.held_mask;
        session->pending_tick_press.pressed_mask = input.pressed_mask;
        session->pending_tick_press.repeated_mask = input.repeated_mask;
    }

    auto& latch = session->substep_latch;
    if (latch.active) {
        input.held_mask |= latch.held_mask;
        input.pressed_mask |= latch.pressed_mask;
        input.repeated_mask |= latch.repeated_mask;
    }
}

void FinishClientReplayTick(const Client& client, sim::GameHost& host, const sim::HostBridge& bridge,
                            const core::RNGHub& rng) {
    auto* session = FindReplaySession(client);
    if (session == nullptr) return;

    auto& latch = session->substep_latch;
    if (!session->pre_tick_sim_tick || QueryLiveSimTick(&host, bridge) != session->pre_tick_sim_tick) {
        latch = {};
    } else if (session->pending_tick_press.active) {
        latch.active = true;
        latch.held_mask |= session->pending_tick_press.held_mask;
        latch.pressed_mask |= session->pending_tick_press.pressed_mask;
        latch.repeated_mask |= session->pending_tick_press.repeated_mask;
    } else if (latch.active && ++latch.host_ticks_held >= kMaxSubstepLatchHostTicks) {
        latch = {};
    }

    const u64 current_tick = session->host_tick;
    StepOracleTick(*session, host, bridge, rng);
    UpdateCrashFlightTick(*session, host, current_tick);
    ++session->host_tick;
}

} // namespace client
