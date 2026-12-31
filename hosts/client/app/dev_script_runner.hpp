#pragma once

// Game-agnostic scriptable DevRoom / DevBridge runner (`--dev-script`,
// `--dev-ipc`, `--dev-report`) attached to Client& without modifying
// client.hpp or client_frame.cpp. Zero game-specific tokens.

#include <engine/client/ui/ui.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/dev_command_registry.hpp>

#include <functional>
#include <istream>
#include <ostream>
#include <vector>

namespace sim {
class GameHost;
struct HostBridge;
} // namespace sim

namespace client {

class Client;
class ClientWindow;
struct Command;
class Media;
struct Options;
class Renderer;

using core::Str;
using core::StrView;
using core::u32;
using core::u64;

struct DevScriptStep {
    Str raw_line{};
    Str verb{};
    Str args{};
};

struct DevScriptRecord {
    u32 index = 0u;
    Str command{};
    bool ok = true;
    Str message{};
    Str data_json{};
    Str error{};
};

struct DevSpellCaptureRecord {
    u32 spell_id = 0u;
    Str name{};
    Str caster{};
    u32 encounter_id = 0u;
    u32 area_id = 0u;
    core::i32 camera_offset_y = 0;
    Str before_path{};
    Str during_path{};
    Str after_path{};
    Str before_still{};
    Str after_still{};
    Str before_video{};
    Str after_video{};
    Str before_frames_dir{};
    Str after_frames_dir{};
    Str before_audio_pcm{};
    Str after_audio_pcm{};
    bool has_audio = false;
    u32 lead_in_ticks = 90u;
    u32 cast_ticks = 240u;
    u32 reaction_settle_ticks = 150u;
    u32 total_ticks = 480u;
    core::f64 duration_sec = 8.0;
    bool cast_ok = false;
    bool capture_ok = false;
    Str metrics_json{};
};

struct DevScriptCallbacks {
    std::function<void(Command)> step_client{};
    std::function<bool(StrView cmd, Str& out_reply)> exec_game_dev{};
    std::function<Str()> query_host_metrics_json{};
    std::function<bool()> should_stop{};
    Str pcm_out_path{};
};

// Parses line-based script text, a JSON array, or NDJSON into sequential steps.
[[nodiscard]] core::Expected<std::vector<DevScriptStep>, Str> ParseDevScriptText(StrView text);
// Parses one single line (plain text or JSON object) for `--dev-ipc`.
[[nodiscard]] core::Opt<DevScriptStep> ParseDevScriptLine(StrView line);

class DevScriptRunner {
public:
    explicit DevScriptRunner(DevScriptCallbacks callbacks = {});

    [[nodiscard]] sim::DevCommandRegistry& Registry() noexcept { return m_registry; }
    [[nodiscard]] const sim::DevCommandRegistry& Registry() const noexcept { return m_registry; }
    [[nodiscard]] DebugHUDRegistry& HudRegistry() noexcept { return m_hud; }
    [[nodiscard]] const DebugHUDRegistry& HudRegistry() const noexcept { return m_hud; }

    void SyncPanelsFromGame();
    void RefreshHudPanels();

    // Executes one step and returns the structured JSON reply envelope.
    [[nodiscard]] Str ExecuteStep(const DevScriptStep& step);
    // Runs a parsed script to completion (or until `quit`). Returns true iff all assertions/waits passed.
    [[nodiscard]] bool RunSteps(const std::vector<DevScriptStep>& steps);
    // Runs interactive NDJSON IPC loop, flushing one JSON line to `out` per input line.
    [[nodiscard]] bool RunIpcLoop(std::istream& in, std::ostream& out);

    [[nodiscard]] bool QuitRequested() const noexcept { return m_quit_requested; }
    [[nodiscard]] bool Failed() const noexcept { return m_assertions_failed > 0u; }
    [[nodiscard]] u32 AssertionsPassed() const noexcept { return m_assertions_passed; }
    [[nodiscard]] u32 AssertionsFailed() const noexcept { return m_assertions_failed; }
    [[nodiscard]] const std::vector<DevScriptRecord>& Records() const noexcept { return m_records; }
    [[nodiscard]] const std::vector<Str>& Captures() const noexcept { return m_captures; }
    [[nodiscard]] const std::vector<DevSpellCaptureRecord>& SpellCaptures() const noexcept { return m_spell_captures; }
    [[nodiscard]] Str BuildReportJson() const;

private:
    void RegisterHostCommands();
    [[nodiscard]] sim::DevCommandResult ForwardOrFallback(StrView verb, StrView args, bool force_json);
    [[nodiscard]] sim::DevCommandResult HandleWaitFrames(StrView args);
    [[nodiscard]] sim::DevCommandResult HandleWaitUntil(StrView args);
    [[nodiscard]] sim::DevCommandResult HandleInput(StrView args);
    [[nodiscard]] sim::DevCommandResult HandleAssert(StrView args);
    [[nodiscard]] sim::DevCommandResult HandleCaptureStill(StrView args);
    [[nodiscard]] sim::DevCommandResult HandleCapturePair(StrView args);
    [[nodiscard]] sim::DevCommandResult HandleCaptureAllSpells(StrView args);
    [[nodiscard]] bool RunSpellCapturePass(bool vanilla, u32 spell_id, u32 lead_in, u32 cast_ticks, u32 reaction_settle,
                                           StrView frames_dir, StrView peak_still, Str& out_before, Str& out_after,
                                           bool& cast_ok, u32& out_lead, u32& out_cast, u32& out_settle);
    [[nodiscard]] bool EvaluatePredicate(StrView expr, Str& out_detail);
    [[nodiscard]] core::Opt<Str> LookupFieldString(StrView field);

    DevScriptCallbacks m_callbacks{};
    sim::DevCommandRegistry m_registry{};
    DebugHUDRegistry m_hud{};
    Str m_last_envelope_json{};
    std::vector<DevScriptRecord> m_records{};
    std::vector<Str> m_captures{};
    std::vector<DevSpellCaptureRecord> m_spell_captures{};
    u32 m_assertions_passed = 0u;
    u32 m_assertions_failed = 0u;
    u64 m_frames_stepped = 0u;
    bool m_quit_requested = false;
};

// Client& attachment hooks (mirroring client_replay.hpp).
void OpenClientDevRunner(Client& client, const Options& options, sim::GameHost& host, sim::HostBridge& bridge,
                         Renderer& renderer, Media& media, std::function<void(Command)> step_client);
void CloseClientDevRunner(Client& client);
[[nodiscard]] bool HasActiveClientDevRunner(const Client& client) noexcept;
void RunClientDevRunner(Client& client, const Options& options, sim::GameHost& host, sim::HostBridge& bridge,
                        ClientWindow& window);
[[nodiscard]] int TakeClientDevRunnerExitCode() noexcept;

} // namespace client
