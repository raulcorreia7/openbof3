#include "dev_overlay.hpp"

#include <string>

namespace client {

namespace {

[[nodiscard]] bool parse_u32_arg(StrView text, u32& out) noexcept {
    if (text.empty()) return false;
    u64 value = 0u;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
        value = value * 10u + static_cast<u64>(ch - '0');
        if (value > 1'000'000u) return false;
    }
    out = static_cast<u32>(value);
    return true;
}

} // namespace

Str DevOverlay::handle_status_command() {
    const DevFrameStats fs = inspector_.frame_stats();
    const bool paused = ctx_.paused != nullptr && *ctx_.paused;
    return Str{"tab="} + Str(dev_inspector_tab_name(inspector_.tab())) + (paused ? " paused" : " live") +
           " fps=" + std::to_string(static_cast<u32>(fs.fps)) + " " + DevInspector::format_reload_summary(snapshot());
}

Str DevOverlay::handle_inspect_command(StrView args) {
    if (args.empty()) {
        inspector_.cycle_tab();
        return "inspector tab: " + Str(dev_inspector_tab_name(inspector_.tab()));
    }
    const auto parsed = parse_dev_inspector_tab(args);
    if (!parsed) return "usage: inspect [summary|frame|memory|entities|reload|off]";
    inspector_.set_tab(*parsed);
    return "inspector tab: " + Str(dev_inspector_tab_name(inspector_.tab()));
}

Str DevOverlay::handle_reload_command(StrView args) {
    if (args.empty() || args == "all") {
        const bool sh = reload_shaders();
        const usize as = reload_assets();
        reload_mods();
        const bool gm = reload_game();
        return "reload all: game=" + Str(gm ? "ok" : "skip/fail") + " shaders=" + Str(sh ? "ok" : "fail") +
               " assets=" + std::to_string(as);
    }
    if (args == "shaders") {
        if (reload_shaders()) return "shaders reloaded";
        const StrView err = ctx_.renderer ? ctx_.renderer->last_shader_error() : StrView{"no renderer"};
        return "shader reload failed: " + Str(err);
    }
    if (args == "assets") return "assets invalidated: " + std::to_string(reload_assets());
    if (args == "mods") {
        reload_mods();
        return "mods reload triggered";
    }
    if (args == "game") return reload_game() ? "game module reloaded" : "game module reload failed/skipped";
    return "usage: reload [game|mods|assets|shaders|all]";
}

Str DevOverlay::handle_entities_command(StrView args) {
    u32 limit = 8u;
    if (!args.empty() && !parse_u32_arg(args, limit)) return "usage: entities [limit]";
    return DevInspector::format_entities_summary(snapshot(), limit);
}

Str DevOverlay::handle_entity_command(StrView args) {
    u32 id = 0u;
    if (!parse_u32_arg(args, id)) return "usage: entity <id>";
    inspector_.set_selected_entity(id);
    return DevInspector::format_entity_detail(snapshot(), id);
}

Str DevOverlay::handle_step_command(StrView args) const {
    u32 count = 1u;
    if (!args.empty() && (!parse_u32_arg(args, count) || count == 0u || count > 3600u)) {
        return "usage: step [1..3600]";
    }
    if (ctx_.paused) *ctx_.paused = true;
    if (ctx_.request_step_frames) ctx_.request_step_frames(count);
    return "step " + std::to_string(count);
}

void DevOverlay::register_commands() {
    console_.register_command("status", "Show inspector, timing, and reload counters",
                              [this](StrView) { return handle_status_command(); });
    console_.register_command("memory", "Show arena, TLSF, and asset memory telemetry",
                              [this](StrView) { return DevInspector::format_memory_summary(snapshot()); });
    console_.register_command("entities", "Show live entity and schema counts",
                              [this](StrView args) { return handle_entities_command(args); });
    console_.register_command("entity", "Inspect dynamic components on entity <id>",
                              [this](StrView args) { return handle_entity_command(args); });
    console_.register_command("inspect", "Switch inspector tab",
                              [this](StrView args) { return handle_inspect_command(args); });
    console_.register_command("reload", "Hot-reload game, mods, assets, shaders, or all",
                              [this](StrView args) { return handle_reload_command(args); });
    console_.register_command("pause", "Pause simulation", [this](StrView) {
        if (ctx_.paused) *ctx_.paused = true;
        return Str{"paused"};
    });
    console_.register_command("resume", "Resume simulation", [this](StrView) {
        if (ctx_.paused) *ctx_.paused = false;
        return Str{"resumed"};
    });
    console_.register_command("step", "Pause and step N simulation ticks",
                              [this](StrView args) { return handle_step_command(args); });
    console_.register_command("quit", "Request clean client shutdown", [this](StrView) {
        if (ctx_.request_quit) *ctx_.request_quit = true;
        return Str{"quitting"};
    });
}

} // namespace client
