#include <engine/client/platform.hpp>
#include <engine/client/renderer.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/world.hpp>

#include "dev_overlay.hpp"

#include <string>

namespace client {

namespace {

constexpr u64 kDecimalRadix = 10u;
constexpr u64 kMaxParsedArg = 1'000'000u;
constexpr u32 kDefaultEntityListLimit = 8u;
constexpr u32 kMaxStepFrames = 3600u;

[[nodiscard]] bool ParseU32Arg(StrView text, u32& out) noexcept {
    if (text.empty()) return false;
    u64 value = 0u;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
        value = value * kDecimalRadix + static_cast<u64>(ch - '0');
        if (value > kMaxParsedArg) return false;
    }
    out = static_cast<u32>(value);
    return true;
}

} // namespace

Str DevOverlay::HandleStatusCommand() {
    const DevFrameStats fs = m_inspector.FrameStats();
    const bool paused = m_ctx.paused != nullptr && *m_ctx.paused;
    return Str{"tab="} + Str(DevInspectorTabName(m_inspector.Tab())) + (paused ? " paused" : " live") +
           " fps=" + std::to_string(static_cast<u32>(fs.fps)) + " " + DevInspector::FormatReloadSummary(Snapshot());
}

Str DevOverlay::HandleInspectCommand(StrView args) {
    if (args.empty()) {
        m_inspector.CycleTab();
        return "inspector tab: " + Str(DevInspectorTabName(m_inspector.Tab()));
    }
    const auto parsed = ParseDevInspectorTab(args);
    if (!parsed) return "usage: inspect [summary|frame|memory|entities|reload|off]";
    m_inspector.SetTab(*parsed);
    return "inspector tab: " + Str(DevInspectorTabName(m_inspector.Tab()));
}

Str DevOverlay::HandleReloadCommand(StrView args) {
    if (args.empty() || args == "all") {
        const bool sh = ReloadShaders();
        const usize as = ReloadAssets();
        ReloadMods();
        const bool gm = ReloadGame();
        return "reload all: game=" + Str(gm ? "ok" : "skip/fail") + " shaders=" + Str(sh ? "ok" : "fail") +
               " assets=" + std::to_string(as);
    }
    if (args == "shaders") {
        if (ReloadShaders()) return "shaders reloaded";
        const StrView err = m_ctx.renderer ? m_ctx.renderer->LastShaderError() : StrView{"no renderer"};
        return "shader reload failed: " + Str(err);
    }
    if (args == "assets") return "assets invalidated: " + std::to_string(ReloadAssets());
    if (args == "mods") {
        ReloadMods();
        return "mods reload triggered";
    }
    if (args == "game") return ReloadGame() ? "game module reloaded" : "game module reload failed/skipped";
    return "usage: reload [game|mods|assets|shaders|all]";
}

Str DevOverlay::HandleEntitiesCommand(StrView args) {
    u32 limit = kDefaultEntityListLimit;
    if (!args.empty() && !ParseU32Arg(args, limit)) return "usage: entities [limit]";
    return DevInspector::FormatEntitiesSummary(Snapshot(), limit);
}

Str DevOverlay::HandleEntityCommand(StrView args) {
    u32 id = 0u;
    if (!ParseU32Arg(args, id)) return "usage: entity <id>";
    m_inspector.SetSelectedEntity(id);
    return DevInspector::FormatEntityDetail(Snapshot(), id);
}

Str DevOverlay::HandleStepCommand(StrView args) const {
    u32 count = 1u;
    if (!args.empty() && (!ParseU32Arg(args, count) || count == 0u || count > kMaxStepFrames)) {
        return "usage: step [1..3600]";
    }
    if (m_ctx.paused) *m_ctx.paused = true;
    if (m_ctx.request_step_frames) m_ctx.request_step_frames(count);
    return "step " + std::to_string(count);
}

void DevOverlay::RegisterCommands() {
    m_console.RegisterCommand("status", "Show inspector, timing, and reload counters",
                              [this](StrView) { return HandleStatusCommand(); });
    m_console.RegisterCommand("memory", "Show arena, TLSF, and asset memory telemetry",
                              [this](StrView) { return DevInspector::FormatMemorySummary(Snapshot()); });
    m_console.RegisterCommand("entities", "Show live entity and schema counts",
                              [this](StrView args) { return HandleEntitiesCommand(args); });
    m_console.RegisterCommand("entity", "Inspect dynamic components on entity <id>",
                              [this](StrView args) { return HandleEntityCommand(args); });
    m_console.RegisterCommand("inspect", "Switch inspector tab",
                              [this](StrView args) { return HandleInspectCommand(args); });
    m_console.RegisterCommand("reload", "Hot-reload game, mods, assets, shaders, or all",
                              [this](StrView args) { return HandleReloadCommand(args); });
    m_console.RegisterCommand("pause", "Pause simulation", [this](StrView) {
        if (m_ctx.paused) *m_ctx.paused = true;
        return Str{"paused"};
    });
    m_console.RegisterCommand("resume", "Resume simulation", [this](StrView) {
        if (m_ctx.paused) *m_ctx.paused = false;
        return Str{"resumed"};
    });
    m_console.RegisterCommand("game", "Execute a game module dev command", [this](StrView args) {
        if (!m_ctx.host) return Str{"no game host"};
        Str reply;
        return m_ctx.host->ExecDevCommand(args, reply) ? reply : Str{"game command failed"};
    });
    m_console.RegisterCommand("step", "Pause and step N simulation ticks",
                              [this](StrView args) { return HandleStepCommand(args); });
    m_console.RegisterCommand("quit", "Request clean client shutdown", [this](StrView) {
        if (m_ctx.request_quit) *m_ctx.request_quit = true;
        return Str{"quitting"};
    });
}

} // namespace client
