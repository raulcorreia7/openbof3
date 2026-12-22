#include <engine/base/log.hpp>

#include "internal.hpp"

#include <chrono>
#include <cmath>
#include <string>

using namespace core;
using openbof::editor_detail::guard;
using openbof::editor_detail::kMaxDtSec;
using openbof::editor_detail::mode_name;
using Clock = std::chrono::steady_clock;

namespace {

[[nodiscard]] bool is_valid_mode_u32(u32 raw) noexcept {
    return raw <= static_cast<u32>(OPENBOF_EDITOR_MODE_STEPPING);
}

[[nodiscard]] bool is_valid_transition(openbof_editor_mode_t from, openbof_editor_mode_t to) noexcept {
    if (from == OPENBOF_EDITOR_MODE_EDIT) {
        return to == OPENBOF_EDITOR_MODE_EDIT || to == OPENBOF_EDITOR_MODE_PLAYING;
    }
    return is_valid_mode_u32(static_cast<u32>(to));
}

} // namespace

namespace openbof::editor_detail {

StrView mode_name(openbof_editor_mode_t mode) noexcept {
    switch (mode) {
    case OPENBOF_EDITOR_MODE_EDIT:
        return "edit";
    case OPENBOF_EDITOR_MODE_PLAYING:
        return "playing";
    case OPENBOF_EDITOR_MODE_PAUSED:
        return "paused";
    case OPENBOF_EDITOR_MODE_STEPPING:
        return "stepping";
    }
    return "unknown";
}

} // namespace openbof::editor_detail

openbof_editor_status_t openbof_editor_host::set_mode(u32 raw_mode) {
    if (!is_valid_mode_u32(raw_mode)) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const auto next = static_cast<openbof_editor_mode_t>(raw_mode);
    if (!is_valid_transition(mode, next)) return OPENBOF_EDITOR_STATUS_INVALID_TRANSITION;
    if (mode == next) return OPENBOF_EDITOR_STATUS_OK;

    if (mode == OPENBOF_EDITOR_MODE_EDIT && next == OPENBOF_EDITOR_MODE_PLAYING) {
        edit_snapshot = sim::save_world_binary(world.registry(), &world.dynamic_storage(), &world.mod_saves());
        has_edit_snapshot = true;
    } else if (next == OPENBOF_EDITOR_MODE_EDIT && has_edit_snapshot) {
        (void)sim::load_world_binary(world.registry(), edit_snapshot.bytes, &world.dynamic_storage(),
                                     &world.mod_saves());
        edit_snapshot.bytes.clear();
        has_edit_snapshot = false;
    }
    mode = next;
    if (mode == OPENBOF_EDITOR_MODE_EDIT) {
        game_host.render_extract(bridge.present_alpha);
    }
    console.append_line(Str{"mode -> "} + Str{mode_name(mode)}, LogLevel::Info, "editor");
    return OPENBOF_EDITOR_STATUS_OK;
}

void openbof_editor_host::run_sim_tick(f64 dt_sec) {
    const auto start = Clock::now();
    world.begin_frame(dt_sec);
    game_host.tick(dt_sec);
    world.end_frame();
    ++tick_count;
    game_host.render_extract(1.0);
    const f64 elapsed_ms = std::chrono::duration<f64, std::milli>(Clock::now() - start).count();
    inspector.record_frame(elapsed_ms, 1u, bridge.frame.quads.size(), bridge.frame.triangles.size(),
                           bridge.frame.labels.size(), bridge.frame.images.size());
}

openbof_editor_status_t openbof_editor_host::tick(f64 dt_sec) {
    if (!std::isfinite(dt_sec) || dt_sec < 0.0 || dt_sec > kMaxDtSec) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    if (mode == OPENBOF_EDITOR_MODE_PLAYING) {
        run_sim_tick(dt_sec);
    } else if (mode == OPENBOF_EDITOR_MODE_STEPPING) {
        run_sim_tick(dt_sec);
        mode = OPENBOF_EDITOR_MODE_PAUSED;
    } else if (mode == OPENBOF_EDITOR_MODE_EDIT) {
        game_host.render_extract(0.0);
    }
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_host::step_frame() {
    if (mode == OPENBOF_EDITOR_MODE_EDIT) {
        return OPENBOF_EDITOR_STATUS_INVALID_TRANSITION;
    }
    mode = OPENBOF_EDITOR_MODE_STEPPING;
    run_sim_tick(fixed_dt_sec);
    mode = OPENBOF_EDITOR_MODE_PAUSED;
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_host::hot_reload(u32 flags) {
    if (flags == OPENBOF_EDITOR_RELOAD_NONE || (flags & ~OPENBOF_EDITOR_RELOAD_ALL) != 0u) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    if (flags == OPENBOF_EDITOR_RELOAD_GAME && !game_host.is_loaded()) {
        return OPENBOF_EDITOR_STATUS_NOT_READY;
    }
    if ((flags & OPENBOF_EDITOR_RELOAD_SHADERS) != 0u) {
        ++shader_reloads;
        inspector.record_reload_event("shaders", true, "software viewport refresh");
        console.append_line("reloaded shaders", LogLevel::Info, "reload");
    }
    if ((flags & OPENBOF_EDITOR_RELOAD_ASSETS) != 0u) {
        const usize invalidated = assets.invalidate_all();
        ++asset_reloads;
        inspector.record_reload_event("assets", true, "invalidated=" + std::to_string(invalidated));
        console.append_line("reloaded assets", LogLevel::Info, "reload");
    }
    if ((flags & OPENBOF_EDITOR_RELOAD_MODS) != 0u) {
        (void)assets.invalidate_all();
        ++mod_reloads;
        inspector.record_reload_event("mods", true, "reloaded");
        console.append_line("reloaded mods", LogLevel::Info, "reload");
    }
    if ((flags & OPENBOF_EDITOR_RELOAD_GAME) != 0u && game_host.is_loaded()) {
        const StrView target = game_module_path.empty() ? StrView{game_host.source_path()} : StrView{game_module_path};
        if (!game_host.reload_dynamic(target)) {
            inspector.record_reload_event("game", false, "reload rejected");
            console.append_line("game reload failed", LogLevel::Error, "reload");
            return OPENBOF_EDITOR_STATUS_LOAD_FAILED;
        }
        ++game_reloads;
        inspector.record_reload_event("game", true, "gen=" + std::to_string(game_host.reload_generation()));
        console.append_line("reloaded game module", LogLevel::Info, "reload");
    }
    return OPENBOF_EDITOR_STATUS_OK;
}

extern "C" {

openbof_editor_status_t openbof_editor_set_mode(openbof_editor_host_t* host, u32 mode) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] { return host->set_mode(mode); });
}

openbof_editor_status_t openbof_editor_get_mode(const openbof_editor_host_t* host, openbof_editor_mode_t* out_mode) {
    if (!host || !out_mode) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    *out_mode = host->mode;
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_tick(openbof_editor_host_t* host, f64 dt_sec) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] { return host->tick(dt_sec); });
}

openbof_editor_status_t openbof_editor_step_frame(openbof_editor_host_t* host) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] { return host->step_frame(); });
}

openbof_editor_status_t openbof_editor_hot_reload(openbof_editor_host_t* host, u32 flags) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] { return host->hot_reload(flags); });
}

} // extern "C"
