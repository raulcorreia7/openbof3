#pragma once

#include <engine/base/asset_store.hpp>
#include <engine/base/io/async_vfs.hpp>
#include <engine/base/jobs.hpp>
#include <engine/base/rng.hpp>
#include <engine/base/scalars.hpp>
#include <engine/client/dev_console.hpp>
#include <engine/client/dev_inspector.hpp>
#include <engine/client/platform.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/reflection.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>
#include <openbof/editor_host.h>

#include <memory>
#include <vector>

namespace openbof::editor_detail {

inline constexpr core::u32 kMaxViewportDim = 16384u;
inline constexpr core::u64 kDefaultRngSeed = 0xED17'0001ULL;
inline constexpr core::f64 kDefaultFixedDtSec = 1.0 / 60.0;
inline constexpr core::f64 kMaxDtSec = 1.0;

struct DrawItem {
    core::u32 layer = 0u;
    core::u32 kind = 0u;
    core::usize index = 0u;
};

struct SubsystemSlot {
    core::Str kind;
    core::Str active;
    std::vector<core::Str> available;
};

struct FeedbackCueRecord {
    core::Str cue_name;
    core::f32 intensity = 0.0f;
    core::u32 duration_ms = 0u;
    core::u64 sequence = 0u;
};

template <typename Fn> openbof_editor_status_t guard(Fn&& fn) noexcept {
    try {
        return fn();
    } catch (...) {
        return OPENBOF_EDITOR_STATUS_INTERNAL_ERROR;
    }
}

[[nodiscard]] openbof_editor_status_t write_string_out(core::StrView text, char* out_buf, core::usize cap,
                                                       core::usize* out_written) noexcept;

[[nodiscard]] core::StrView mode_name(openbof_editor_mode_t mode) noexcept;

[[nodiscard]] core::Str json_escape(core::StrView text);
[[nodiscard]] sim::SchemaDesc make_transform_schema();
[[nodiscard]] core::usize live_entity_count(const sim::SimWorld& world) noexcept;
[[nodiscard]] core::Str format_single_entity_json(const sim::SimWorld& world, entt::entity e,
                                                  const sim::SchemaDesc& transform_schema);
[[nodiscard]] openbof_editor_status_t apply_component_json(sim::SimWorld& world,
                                                           const sim::SchemaDesc& transform_schema, core::u64 entity_id,
                                                           core::StrView component_name, core::StrView component_json);
void init_default_subsystems(openbof_editor_host& host);

} // namespace openbof::editor_detail

// Global namespace is required to match `typedef struct openbof_editor_host openbof_editor_host_t;` in editor_host.h.
struct openbof_editor_host {
    core::JobSystem jobs{2u};
    io::AsyncVFS vfs{jobs};
    core::AssetStore assets{vfs};
    core::RNGHub rng{openbof::editor_detail::kDefaultRngSeed};
    sim::SimWorld world;
    sim::HostBridge& bridge;
    sim::GameHost game_host;
    client::DevConsole console;
    client::DevInspector inspector;
    sim::SchemaDesc transform_schema;
    std::vector<std::unique_ptr<io::IFileWatcher>> watchers;
    std::vector<openbof::editor_detail::DrawItem> draw_items;
    sim::WorldSnapshotBinary edit_snapshot{};
    bool has_edit_snapshot = false;

    core::Str game_module_path;
    core::Str shader_dir;
    openbof_editor_mode_t mode = OPENBOF_EDITOR_MODE_EDIT;
    core::u32 width = 0u;
    core::u32 height = 0u;
    core::f64 fixed_dt_sec = openbof::editor_detail::kDefaultFixedDtSec;
    core::u64 tick_count = 0u;
    core::u64 game_reloads = 0u;
    core::u64 mod_reloads = 0u;
    core::u64 asset_reloads = 0u;
    core::u64 shader_reloads = 0u;
    core::u64 last_drained_log_seq = 0u;
    std::vector<openbof::editor_detail::SubsystemSlot> subsystems;
    openbof::editor_detail::FeedbackCueRecord last_feedback_cue{};
    core::u64 feedback_cue_count = 0u;
    core::Str last_reloaded_asset;

    openbof_editor_host(const openbof_editor_config_t& config, core::f64 resolved_dt);
    ~openbof_editor_host();

    openbof_editor_host(const openbof_editor_host&) = delete;
    openbof_editor_host& operator=(const openbof_editor_host&) = delete;

    void add_watcher(core::StrView dir);
    void register_dir_list(const char* const* dirs, core::usize count);
    [[nodiscard]] client::DevInspectorSnapshot inspector_snapshot() const noexcept;
    [[nodiscard]] openbof_editor_status_t set_mode(core::u32 raw_mode);
    void run_sim_tick(core::f64 dt_sec);
    [[nodiscard]] openbof_editor_status_t tick(core::f64 dt_sec);
    [[nodiscard]] openbof_editor_status_t step_frame();
    [[nodiscard]] openbof_editor_status_t hot_reload(core::u32 flags);
    void collect_draw_items(const sim::RenderFrameOutput& frame);
    void render_into_rgba(core::u8* out_rgba);
    [[nodiscard]] core::Str format_pending_logs(core::u64& out_high_seq) const;
    void register_session_commands();
    void register_entity_commands();
    void register_commands();
};
