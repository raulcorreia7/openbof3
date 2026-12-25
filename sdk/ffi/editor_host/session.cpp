#include <engine/core/log/log.hpp>

#include "internal.hpp"

#include <chrono>
#include <cmath>
#include <string>

using namespace core;
using openbof::detail::editor::Guard;
using openbof::detail::editor::kMaxDtSec;
using openbof::detail::editor::ModeName;
using Clock = std::chrono::steady_clock;

namespace {

[[nodiscard]] bool IsValidModeU32(u32 raw) noexcept {
    return raw <= static_cast<u32>(OPENBOF_EDITOR_MODE_STEPPING);
}

[[nodiscard]] bool IsValidTransition(openbof_editor_mode_t from, openbof_editor_mode_t to) noexcept {
    if (from == OPENBOF_EDITOR_MODE_EDIT) {
        return to == OPENBOF_EDITOR_MODE_EDIT || to == OPENBOF_EDITOR_MODE_PLAYING;
    }
    return IsValidModeU32(static_cast<u32>(to));
}

} // namespace

namespace openbof::detail::editor {

StrView ModeName(openbof_editor_mode_t mode) noexcept {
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

} // namespace openbof::detail::editor

openbof_editor_status_t openbof_editor_host::SetMode(u32 raw_mode) {
    if (!IsValidModeU32(raw_mode)) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const auto next = static_cast<openbof_editor_mode_t>(raw_mode);
    if (!IsValidTransition(mode, next)) return OPENBOF_EDITOR_STATUS_INVALID_TRANSITION;
    if (mode == next) return OPENBOF_EDITOR_STATUS_OK;

    if (mode == OPENBOF_EDITOR_MODE_EDIT && next == OPENBOF_EDITOR_MODE_PLAYING) {
        edit_snapshot = sim::SaveWorldBinary(world.Registry(), &world.DynamicStorage(), &world.ModSaves());
        has_edit_snapshot = true;
        edit_module_bytes.clear();
        edit_module_schema = 0u;
        has_edit_module_snapshot = game_host.SaveModuleState(edit_module_schema, edit_module_bytes);
    } else if (next == OPENBOF_EDITOR_MODE_EDIT) {
        if (has_edit_snapshot) {
            (void)sim::LoadWorldBinary(world.Registry(), edit_snapshot.bytes, &world.DynamicStorage(),
                                       &world.ModSaves());
            edit_snapshot.bytes.clear();
            has_edit_snapshot = false;
        }
        if (has_edit_module_snapshot) {
            (void)game_host.RestoreModuleState(edit_module_schema, edit_module_bytes);
            edit_module_bytes.clear();
            edit_module_schema = 0u;
            has_edit_module_snapshot = false;
        }
    }
    mode = next;
    if (mode == OPENBOF_EDITOR_MODE_EDIT) {
        game_host.RenderExtract(bridge.present_alpha);
        openbof::detail::editor::SyncLiveStateDomainsFromBridge(*this);
    }
    console.AppendLine(Str{"mode -> "} + Str{ModeName(mode)}, LogLevel::Info, "editor");
    return OPENBOF_EDITOR_STATUS_OK;
}

void openbof_editor_host::RunSimTick(f64 dt_sec) {
    const auto start = Clock::now();
    world.BeginFrame(dt_sec);
    game_host.Tick(dt_sec);
    world.EndFrame();
    ++tick_count;
    game_host.RenderExtract(1.0);
    openbof::detail::editor::SyncLiveStateDomainsFromBridge(*this);
    const f64 elapsed_ms = std::chrono::duration<f64, std::milli>(Clock::now() - start).count();
    inspector.RecordFrame(elapsed_ms, 1u, bridge.frame.quads.size(), bridge.frame.triangles.size(),
                          bridge.frame.labels.size(), bridge.frame.images.size());
}

openbof_editor_status_t openbof_editor_host::Tick(f64 dt_sec) {
    if (!std::isfinite(dt_sec) || dt_sec < 0.0 || dt_sec > kMaxDtSec) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    if (mode == OPENBOF_EDITOR_MODE_PLAYING) {
        RunSimTick(dt_sec * time_scale);
    } else if (mode == OPENBOF_EDITOR_MODE_STEPPING) {
        RunSimTick(dt_sec * time_scale);
        mode = OPENBOF_EDITOR_MODE_PAUSED;
    } else if (mode == OPENBOF_EDITOR_MODE_EDIT) {
        game_host.RenderExtract(0.0);
        openbof::detail::editor::SyncLiveStateDomainsFromBridge(*this);
    }
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_host::StepFrame() {
    if (mode == OPENBOF_EDITOR_MODE_EDIT) {
        return OPENBOF_EDITOR_STATUS_INVALID_TRANSITION;
    }
    mode = OPENBOF_EDITOR_MODE_STEPPING;
    RunSimTick(fixed_dt_sec * time_scale);
    mode = OPENBOF_EDITOR_MODE_PAUSED;
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_host::HotReload(u32 flags) {
    if (flags == OPENBOF_EDITOR_RELOAD_NONE || (flags & ~OPENBOF_EDITOR_RELOAD_ALL) != 0u) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    if (flags == OPENBOF_EDITOR_RELOAD_GAME && !game_host.IsLoaded()) {
        return OPENBOF_EDITOR_STATUS_NOT_READY;
    }
    if ((flags & OPENBOF_EDITOR_RELOAD_SHADERS) != 0u) {
        ++shader_reloads;
        inspector.RecordReloadEvent("shaders", true, "software viewport refresh");
        console.AppendLine("reloaded shaders", LogLevel::Info, "reload");
    }
    if ((flags & OPENBOF_EDITOR_RELOAD_ASSETS) != 0u) {
        const usize invalidated = assets.InvalidateAll();
        ++asset_reloads;
        inspector.RecordReloadEvent("assets", true, "invalidated=" + std::to_string(invalidated));
        console.AppendLine("reloaded assets", LogLevel::Info, "reload");
    }
    if ((flags & OPENBOF_EDITOR_RELOAD_MODS) != 0u) {
        (void)assets.InvalidateAll();
        ++mod_reloads;
        inspector.RecordReloadEvent("mods", true, "reloaded");
        console.AppendLine("reloaded mods", LogLevel::Info, "reload");
    }
    if ((flags & OPENBOF_EDITOR_RELOAD_GAME) != 0u && game_host.IsLoaded()) {
        const StrView target = game_module_path.empty() ? StrView{game_host.SourcePath()} : StrView{game_module_path};
        if (!game_host.ReloadDynamic(target)) {
            inspector.RecordReloadEvent("game", false, "reload rejected");
            console.AppendLine("game reload failed", LogLevel::Error, "reload");
            return OPENBOF_EDITOR_STATUS_LOAD_FAILED;
        }
        ++game_reloads;
        inspector.RecordReloadEvent("game", true, "gen=" + std::to_string(game_host.ReloadGeneration()));
        console.AppendLine("reloaded game module", LogLevel::Info, "reload");
    }
    return OPENBOF_EDITOR_STATUS_OK;
}

extern "C" {

openbof_editor_status_t openbof_editor_set_mode(openbof_editor_host_t* host, u32 mode) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return Guard([&] { return host->SetMode(mode); });
}

openbof_editor_status_t openbof_editor_get_mode(const openbof_editor_host_t* host, openbof_editor_mode_t* out_mode) {
    if (!host || !out_mode) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    *out_mode = host->mode;
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_tick(openbof_editor_host_t* host, f64 dt_sec) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return Guard([&] { return host->Tick(dt_sec); });
}

openbof_editor_status_t openbof_editor_step_frame(openbof_editor_host_t* host) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return Guard([&] { return host->StepFrame(); });
}

openbof_editor_status_t openbof_editor_hot_reload(openbof_editor_host_t* host, u32 flags) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return Guard([&] { return host->HotReload(flags); });
}

} // extern "C"
