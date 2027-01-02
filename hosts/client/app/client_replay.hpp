#pragma once

#include <engine/core/strings.hpp>

namespace core {
class RNGHub;
} // namespace core

namespace sim {
class GameHost;
struct HostBridge;
struct InputSnapshot;
} // namespace sim

namespace client {

class Client;
struct Command;
struct Options;

// Called once at the end of Client::Open() to initialize replay playback/recording,
// startup save/snapshot loading, golden digest verification, and flight-recorder state.
void OpenClientReplay(Client& client, const Options& options, sim::GameHost& host, sim::HostBridge& bridge,
                      core::RNGHub& rng);

// Called once at the start of Client::Close() (before unloading the game module) to flush
// recorded replays, save --save-snapshot, finalize --compare-golden, and detach flight state.
void CloseClientReplay(Client& client, const Options& options, sim::GameHost& host, sim::HostBridge& bridge);

// Replay loop & sub-step input latch hooks used by client_loop.cpp and client_audio_sync.cpp.
[[nodiscard]] bool HasActiveClientReplay(const Client& client) noexcept;
[[nodiscard]] bool ClientReplayReachedFrameLimit(const Client& client) noexcept;
[[nodiscard]] bool StepClientReplayCommand(Client& client, const sim::HostBridge& bridge, Command& out_cmd);
void FailClientReplay(const Client& client, core::StrView reason);
void FinishClientRoute(const Client& client, const sim::HostBridge& bridge);
[[nodiscard]] bool HasPendingClientSubstepInput(const Client& client) noexcept;
void PrepareClientReplayInput(const Client& client, sim::InputSnapshot& input, const sim::HostBridge& bridge);
void FinishClientReplayTick(const Client& client, sim::GameHost& host, const sim::HostBridge& bridge,
                            const core::RNGHub& rng);

// Process-level executable path, signal/watchdog crash handler, and exit-code hooks for main.cpp.
void SetClientExecutablePath(core::StrView argv0);
void InstallClientCrashHandlers(const Options& options);
void UninstallClientCrashHandlers() noexcept;
void NotifyClientWatchdogBeat(const Client& client) noexcept;
[[nodiscard]] core::Str DumpClientCrashBundle(const Client& client, core::StrView reason);
[[nodiscard]] int TakeClientReplayExitCode() noexcept;

} // namespace client
