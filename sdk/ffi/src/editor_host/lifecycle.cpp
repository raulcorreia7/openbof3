#include "internal.hpp"

#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

using namespace core;
using client::DevInspectorSnapshot;
using client::MakePollingFileWatcher;
using openbof::detail::editor::Guard;
using openbof::detail::editor::kDefaultFixedDtSec;
using openbof::detail::editor::kMaxDtSec;
using openbof::detail::editor::kMaxViewportDim;
using openbof::detail::editor::MakeTransformSchema;
using sim::HostBridge;
using sim::InputSnapshot;
using sim::ModSources;

namespace {

constexpr usize kInitialDrawReserve = 256u;
constexpr u32 kFileWatchPollIntervalMs = 100u;

[[nodiscard]] bool IsValidViewport(u32 width, u32 height) noexcept {
    return width > 0u && height > 0u && width <= kMaxViewportDim && height <= kMaxViewportDim;
}

[[nodiscard]] bool IsValidDirList(const char* const* dirs, usize count) noexcept {
    return count == 0u || dirs != nullptr;
}

[[nodiscard]] bool ValidateConfig(const openbof_editor_config_t* config, f64& out_fixed_dt) noexcept {
    if (!config || config->abi_version != OPENBOF_EDITOR_ABI_VERSION ||
        config->struct_size < sizeof(openbof_editor_config_t)) {
        return false;
    }
    if (!IsValidViewport(config->width, config->height)) return false;
    if (!IsValidDirList(config->asset_dirs, config->asset_dir_count) ||
        !IsValidDirList(config->mod_dirs, config->mod_dir_count)) {
        return false;
    }

    const f64 dt = config->fixed_dt_sec == 0.0 ? kDefaultFixedDtSec : config->fixed_dt_sec;
    if (!std::isfinite(dt) || dt <= 0.0 || dt > kMaxDtSec) return false;
    out_fixed_dt = dt;
    return true;
}

} // namespace

namespace openbof::detail::editor {

openbof_editor_status_t WriteStringOut(StrView text, char* out_buf, usize cap, usize* out_written) noexcept {
    if (!out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    const usize needed = text.size() + 1u;
    *out_written = needed;
    if (!out_buf) {
        return OPENBOF_EDITOR_STATUS_OK;
    }
    if (cap < needed) {
        return OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL;
    }
    if (!text.empty()) {
        std::memcpy(out_buf, text.data(), text.size());
    }
    out_buf[text.size()] = '\0';
    return OPENBOF_EDITOR_STATUS_OK;
}

} // namespace openbof::detail::editor

openbof_editor_host::openbof_editor_host(const openbof_editor_config_t& config, f64 resolved_dt)
    : bridge(world.Registry().ctx().emplace<HostBridge>()), game_host(world, &jobs, &assets, nullptr, &rng),
      luau_host(world), transform_schema(MakeTransformSchema()), width(config.width), height(config.height),
      fixed_dt_sec(resolved_dt) {
    world.Reflection().RegisterSchema(transform_schema);
    bridge.width = width;
    bridge.height = height;
    if (config.profile_dir && config.profile_dir[0] != '\0') {
        bridge.profile_dir = config.profile_dir;
    }
    if (config.game_module_path && config.game_module_path[0] != '\0') {
        game_module_path = config.game_module_path;
    }
    if (config.shader_dir && config.shader_dir[0] != '\0') {
        shader_dir = config.shader_dir;
        AddWatcher(shader_dir);
    }
    RegisterDirList(config.asset_dirs, config.asset_dir_count);
    if (config.mod_dir_count > 0u) {
        ModSources mods{};
        mods.paths.reserve(config.mod_dir_count);
        for (usize i = 0u; i < config.mod_dir_count; ++i) {
            if (config.mod_dirs[i] && config.mod_dirs[i][0] != '\0') {
                mods.paths.emplace_back(config.mod_dirs[i]);
                AddWatcher(mods.paths.back());
            }
        }
        if (mods.paths.size() == 1u) bridge.mod_path = mods.paths.front();
        if (!mods.paths.empty()) world.Registry().ctx().emplace<ModSources>(std::move(mods));
    }
    draw_items.reserve(kInitialDrawReserve);
    if ((config.flags & OPENBOF_EDITOR_CONFIG_FLAG_NO_LOG_SINK) == 0u) {
        console.AttachLogSink();
    }
    openbof::detail::editor::InitDefaultSubsystems(*this);
    openbof::detail::editor::InitDefaultStateDomains(*this);
    active_scene_json = R"({"area_id":"area024","scene_id":5,"mode":"title"})";
    RegisterCommands();
}

openbof_editor_host::~openbof_editor_host() {
    console.DetachLogSink();
    game_host.Unload();
}

void openbof_editor_host::AddWatcher(StrView dir) {
    auto watcher = MakePollingFileWatcher(kFileWatchPollIntervalMs);
    if (watcher && watcher->WatchDirectory(dir)) {
        watchers.push_back(std::move(watcher));
    }
}

void openbof_editor_host::RegisterDirList(const char* const* dirs, usize count) {
    for (usize i = 0u; i < count; ++i) {
        if (dirs[i] && dirs[i][0] != '\0') {
            AddWatcher(dirs[i]);
        }
    }
}

DevInspectorSnapshot openbof_editor_host::InspectorSnapshot() const noexcept {
    DevInspectorSnapshot snap{};
    snap.world = &world;
    snap.assets = &assets;
    snap.game_generation = game_host.ReloadGeneration();
    snap.game_path = game_module_path;
    snap.game_reloads = game_reloads;
    snap.mod_reloads = mod_reloads;
    snap.asset_reloads = asset_reloads;
    snap.shader_reloads = shader_reloads;
    snap.paused = (mode == OPENBOF_EDITOR_MODE_PAUSED);
    snap.selected_entity = inspector.SelectedEntity();
    return snap;
}

extern "C" {

u32 openbof_editor_abi_version(void) {
    return OPENBOF_EDITOR_ABI_VERSION;
}

openbof_editor_status_t openbof_editor_create(const openbof_editor_config_t* config, openbof_editor_host_t** out_host) {
    if (!out_host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    *out_host = nullptr;
    f64 fixed_dt = kDefaultFixedDtSec;
    if (!ValidateConfig(config, fixed_dt)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        auto host = std::make_unique<openbof_editor_host>(*config, fixed_dt);
        if (!host->game_module_path.empty()) {
            if (!host->game_host.LoadDynamic(host->game_module_path)) {
                return OPENBOF_EDITOR_STATUS_LOAD_FAILED;
            }
            host->game_host.RenderExtract(0.0);
            openbof::detail::editor::SyncLiveStateDomainsFromBridge(*host);
        }
        *out_host = host.release();
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

void openbof_editor_destroy(openbof_editor_host_t* host) {
    delete host;
}

openbof_editor_status_t openbof_editor_set_input(openbof_editor_host_t* host, const openbof_editor_input_t* input) {
    if (!host || !input) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    if (!std::isfinite(input->move_x) || !std::isfinite(input->move_y)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    host->bridge.input = InputSnapshot{input->held_mask, input->pressed_mask, input->move_x, input->move_y};
    return OPENBOF_EDITOR_STATUS_OK;
}

} // extern "C"
