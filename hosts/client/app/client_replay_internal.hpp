#pragma once

// Internal coordination header shared strictly by client_replay.cpp, client_oracle.cpp, and client_crash.cpp.

#include <engine/core/crash_report.hpp>
#include <engine/sim/replay.hpp>

#include "client_replay.hpp"
#include "command.hpp"

#include <deque>
#include <filesystem>
#include <fstream>
#include <vector>

namespace client::replay_detail {

using core::byte;
using core::ByteSpan;
using core::Expected;
using core::f32;
using core::Opt;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::usize;
namespace fs = std::filesystem;

struct SubstepInputLatch {
    bool active = false;
    u32 held_mask = 0u;
    u32 pressed_mask = 0u;
    u32 repeated_mask = 0u;
    u32 host_ticks_held = 0u;
};

struct PendingTickPress {
    bool active = false;
    u32 held_mask = 0u;
    u32 pressed_mask = 0u;
    u32 repeated_mask = 0u;
};

struct ClientReplaySession {
    const Client* client = nullptr;
    sim::GameHost* host = nullptr;
    Str profile_dir;
    Str crash_dir;
    Str disc;
    Str disc_url;
    Str vfs_url;
    Str game;
    Str adapter;
    Str lang;
    std::vector<Str> packs;
    bool standalone = false;
    bool vanilla = false;

    Str record_input_path;
    Str save_snapshot_path;
    u32 max_frames = 0u;
    u64 host_tick = 0u;
    u64 pre_tick_sim_tick = 0u;
    bool has_pre_tick_sim_tick = false;
    bool stop_requested = false;
    bool golden_failed = false;

    sim::ReplayPlayer player{};
    sim::ReplayRecorder recorder{};
    core::FlightRecorder flight{};
    SubstepInputLatch substep_latch{};
    PendingTickPress pending_tick_press{};
    std::deque<Command> pending_commands{};

    std::ofstream digest_out{};
    std::vector<Str> golden_lines{};
    u64 golden_compared_ticks = 0u;
};

// Session registry & shared replay helpers (defined in client_replay.cpp).
[[nodiscard]] ClientReplaySession* FindReplaySession(const Client& client);
[[nodiscard]] Str ReplayExecutableName();
void SetReplayExecutableName(StrView name);
void SetReplayExitCode(int code) noexcept;
[[nodiscard]] Expected<std::vector<byte>, Str> ReadBinaryHostFile(const fs::path& path);
[[nodiscard]] Expected<Str, Str> ReadTextHostFile(const fs::path& path);
[[nodiscard]] bool WriteBinaryHostFile(const fs::path& path, ByteSpan bytes);
[[nodiscard]] bool WriteTextHostFile(const fs::path& path, StrView text);
[[nodiscard]] Expected<std::vector<byte>, Str> CaptureObsvSnapshotBytes(const sim::GameHost& host);

// Oracle digest & golden verification helpers (defined in client_oracle.cpp).
[[nodiscard]] Opt<u64> QueryLiveSimTick(const sim::GameHost* host, const sim::HostBridge& bridge);
void QueryLiveReplayWorld(const sim::GameHost* host, const sim::HostBridge& bridge, Str& out_mode, Str& out_area);
void OpenOracleStreams(ClientReplaySession& session, const Options& options);
void StepOracleTick(ClientReplaySession& session, sim::GameHost& host, const sim::HostBridge& bridge,
                    const core::RNGHub& rng);
void CloseOracleStreams(ClientReplaySession& session);

// Flight-recorder & crash-bundle hooks (defined in client_crash.cpp).
void ApplyCrashBundleRngSeed(const Options& options, core::RNGHub& rng);
void AttachCrashSession(ClientReplaySession& session, core::RNGHub& rng);
void DetachCrashSession(const ClientReplaySession& session) noexcept;
void RecordCrashFlightInput(ClientReplaySession& session, const sim::CanonicalInputFrame& canonical) noexcept;
void UpdateCrashFlightTick(ClientReplaySession& session, const sim::GameHost& host, u64 current_tick);

} // namespace client::replay_detail
