#include <engine/sim/components.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>

using namespace core;
using client::DevConsole;
using client::DevFrameStats;
using client::DevInspector;
using client::parse_dev_inspector_tab;
using openbof::editor_detail::format_single_entity_json;
using openbof::editor_detail::guard;
using openbof::editor_detail::live_entity_count;
using openbof::editor_detail::mode_name;
using openbof::editor_detail::write_string_out;
using sim::Transform;

namespace {

[[nodiscard]] bool parse_mode_name(StrView name, openbof_editor_mode_t& out) noexcept {
    if (name == "edit") {
        out = OPENBOF_EDITOR_MODE_EDIT;
        return true;
    }
    if (name == "play" || name == "playing") {
        out = OPENBOF_EDITOR_MODE_PLAYING;
        return true;
    }
    if (name == "pause" || name == "paused") {
        out = OPENBOF_EDITOR_MODE_PAUSED;
        return true;
    }
    if (name == "step" || name == "stepping") {
        out = OPENBOF_EDITOR_MODE_STEPPING;
        return true;
    }
    return false;
}

[[nodiscard]] bool parse_u64_arg(StrView text, u64& out) noexcept {
    if (text.empty()) return false;
    u64 value = 0u;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        const u64 digit = static_cast<u64>(c - '0');
        if (value > (std::numeric_limits<u64>::max() - digit) / 10u) return false;
        value = value * 10u + digit;
    }
    out = value;
    return true;
}

[[nodiscard]] u32 parse_reload_flag(StrView args, bool& out_valid) noexcept {
    out_valid = true;
    if (args.empty() || args == "all") return OPENBOF_EDITOR_RELOAD_ALL;
    if (args == "game") return OPENBOF_EDITOR_RELOAD_GAME;
    if (args == "assets") return OPENBOF_EDITOR_RELOAD_ASSETS;
    if (args == "shaders") return OPENBOF_EDITOR_RELOAD_SHADERS;
    if (args == "mods") return OPENBOF_EDITOR_RELOAD_MODS;
    out_valid = false;
    return OPENBOF_EDITOR_RELOAD_NONE;
}

} // namespace

Str openbof_editor_host::format_pending_logs(u64& out_high_seq) const {
    const auto entries = console.snapshot_logs(DevConsole::kMaxLogLines);
    Str out;
    out_high_seq = last_drained_log_seq;
    for (const auto& entry : entries) {
        if (entry.sequence <= last_drained_log_seq) continue;
        out += '[';
        out += entry.channel;
        out += "] ";
        out += entry.message;
        out.push_back('\n');
        out_high_seq = std::max(entry.sequence, out_high_seq);
    }
    return out;
}

void openbof_editor_host::register_session_commands() {
    console.register_command("status", "Show mode, tick count, entities, and reloads", [this](StrView) {
        const u64 total_reloads = game_reloads + mod_reloads + asset_reloads + shader_reloads;
        return Str{"mode="} + Str{mode_name(mode)} + " ticks=" + std::to_string(tick_count) +
               " entities=" + std::to_string(live_entity_count(world)) + " reloads=" + std::to_string(total_reloads);
    });
    console.register_command("mode", "Switch editor mode [edit|play|pause|step]", [this](StrView args) -> Str {
        if (args.empty()) return Str{"mode="} + Str{mode_name(mode)};
        openbof_editor_mode_t next = OPENBOF_EDITOR_MODE_EDIT;
        if (!parse_mode_name(args, next)) return "usage: mode [edit|play|pause|step]";
        const auto st = set_mode(next);
        return st == OPENBOF_EDITOR_STATUS_OK ? (Str{"mode="} + Str{mode_name(mode)}) : Str{"invalid transition"};
    });
    console.register_command("step", "Step one simulation frame", [this](StrView) -> Str {
        return step_frame() == OPENBOF_EDITOR_STATUS_OK ? Str{"stepped"} : Str{"invalid transition"};
    });
    console.register_command("memory", "Show memory telemetry",
                             [this](StrView) { return DevInspector::format_memory_summary(inspector_snapshot()); });
    console.register_command("inspect", "Set inspector tab", [this](StrView args) -> Str {
        if (args.empty()) {
            inspector.cycle_tab();
            return Str{"tab="} + Str{client::dev_inspector_tab_name(inspector.tab())};
        }
        const auto tab = parse_dev_inspector_tab(args);
        if (!tab) return "usage: inspect [off|summary|frame|memory|entities|reload]";
        inspector.set_tab(*tab);
        return Str{"tab="} + Str{client::dev_inspector_tab_name(inspector.tab())};
    });
    console.register_command("reload", "Hot-reload [all|game|assets|shaders|mods]", [this](StrView args) -> Str {
        bool valid = false;
        const u32 flags = parse_reload_flag(args, valid);
        if (!valid) return "usage: reload [all|game|assets|shaders|mods]";
        return hot_reload(flags) == OPENBOF_EDITOR_STATUS_OK ? Str{"reloaded"} : Str{"reload failed"};
    });
}

void openbof_editor_host::register_entity_commands() {
    console.register_command("spawn", "Create an entity with default Transform", [this](StrView) -> Str {
        const entt::entity e = world.registry().create();
        world.registry().emplace<Transform>(e, Transform{});
        return std::to_string(static_cast<u64>(entt::to_integral(e)));
    });
    console.register_command("destroy", "Destroy entity <id>", [this](StrView args) -> Str {
        u64 raw = 0u;
        if (!parse_u64_arg(args, raw)) return "usage: destroy <id>";
        const auto e = static_cast<entt::entity>(raw);
        if (!world.registry().valid(e)) return "invalid entity";
        world.registry().destroy(e);
        return "destroyed " + std::to_string(raw);
    });
    console.register_command("entities", "Summarize live entities and schemas",
                             [this](StrView) { return DevInspector::format_entities_summary(inspector_snapshot()); });
    console.register_command("entity", "Inspect entity <id>", [this](StrView args) -> Str {
        u64 raw = 0u;
        if (!parse_u64_arg(args, raw)) return "usage: entity <id>";
        const auto e = static_cast<entt::entity>(raw);
        if (!world.registry().valid(e)) return "invalid entity";
        return format_single_entity_json(world, e, transform_schema);
    });
}

void openbof_editor_host::register_commands() {
    register_session_commands();
    register_entity_commands();
}

extern "C" {

openbof_editor_status_t openbof_editor_exec_command(openbof_editor_host_t* host, const char* cmd, char* out_buf,
                                                    usize cap, usize* out_written) {
    if (!host || !cmd || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const Str response = host->console.execute(StrView{cmd});
        return write_string_out(response, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_poll_metrics(const openbof_editor_host_t* host,
                                                    openbof_editor_metrics_t* out_metrics) {
    if (!host || !out_metrics) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const DevFrameStats fs = host->inspector.frame_stats();
    const auto mem = host->world.memory().telemetry();
    std::memset(out_metrics, 0, sizeof(*out_metrics));
    out_metrics->frame_time_ms = fs.last_ms;
    out_metrics->avg_frame_time_ms = fs.avg_ms;
    out_metrics->tick_count = host->tick_count;
    out_metrics->entity_count = static_cast<u64>(live_entity_count(host->world));
    out_metrics->memory_bytes = static_cast<u64>(mem.frame_committed + mem.scene_committed + mem.tlsf_used);
    out_metrics->hot_reload_count = host->game_reloads + host->mod_reloads + host->asset_reloads + host->shader_reloads;
    out_metrics->game_reload_generation = host->game_host.reload_generation();
    out_metrics->viewport_width = host->width;
    out_metrics->viewport_height = host->height;
    out_metrics->mode = static_cast<u32>(host->mode);
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_drain_logs(openbof_editor_host_t* host, char* out_buf, usize cap,
                                                  usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        u64 high_seq = host->last_drained_log_seq;
        const Str logs = host->format_pending_logs(high_seq);
        const auto st = write_string_out(logs, out_buf, cap, out_written);
        if (st == OPENBOF_EDITOR_STATUS_OK && out_buf != nullptr) {
            host->last_drained_log_seq = high_seq;
        }
        return st;
    });
}

} // extern "C"
