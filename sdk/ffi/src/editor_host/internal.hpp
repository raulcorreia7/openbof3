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
#include <engine/sim/luau_host.hpp>
#include <engine/sim/reflection.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>
#include <openbof/editor_host.h>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace openbof::detail::editor {

inline constexpr core::u32 kMaxViewportDim = 16384u;
inline constexpr core::u64 kDefaultRngSeed = 0xED17'0001ULL;
inline constexpr core::f64 kDefaultFixedDtSec = 1.0 / 60.0;
inline constexpr core::f64 kMaxDtSec = 1.0;
inline constexpr core::f64 kMinTimeScale = 0.0;
inline constexpr core::f64 kMaxTimeScale = 16.0;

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

template <typename Fn> openbof_editor_status_t Guard(Fn&& fn) noexcept {
    try {
        return fn();
    } catch (...) {
        return OPENBOF_EDITOR_STATUS_INTERNAL_ERROR;
    }
}

[[nodiscard]] openbof_editor_status_t WriteStringOut(core::StrView text, char* out_buf, core::usize cap,
                                                     core::usize* out_written) noexcept;

[[nodiscard]] core::StrView ModeName(openbof_editor_mode_t mode) noexcept;

[[nodiscard]] sim::SchemaDesc MakeTransformSchema();
[[nodiscard]] core::usize LiveEntityCount(const sim::SimWorld& world) noexcept;
[[nodiscard]] core::Str FormatSingleEntityJson(const sim::SimWorld& world, entt::entity e,
                                               const sim::SchemaDesc& transform_schema);
[[nodiscard]] openbof_editor_status_t ApplyComponentJson(sim::SimWorld& world, const sim::SchemaDesc& transform_schema,
                                                         core::u64 entity_id, core::StrView component_name,
                                                         core::StrView component_json);
void InitDefaultSubsystems(openbof_editor_host& host);
void InitDefaultStateDomains(openbof_editor_host& host);
void SyncLiveStateDomainsFromBridge(openbof_editor_host& host);
[[nodiscard]] openbof_editor_status_t SpawnEntityFromPrefab(openbof_editor_host& host, core::StrView prefab_json,
                                                            core::u64& out_entity_id);
[[nodiscard]] openbof_editor_status_t MergeJsonObjectPatch(core::StrView base_json, core::StrView patch_json,
                                                           core::Str& out_merged);

} // namespace openbof::detail::editor

// Global namespace is required to match `typedef struct openbof_editor_host openbof_editor_host_t;` in editor_host.h.
struct openbof_editor_host {
    core::JobSystem jobs{2u};
    io::AsyncVFS vfs{jobs};
    core::AssetSystem assets{vfs};
    core::RNGHub rng{openbof::detail::editor::kDefaultRngSeed};
    sim::SimWorld world;
    sim::HostBridge& bridge;
    sim::GameHost game_host;
    sim::LuauHost luau_host;
    client::DevConsole console;
    client::DevInspector inspector;
    sim::SchemaDesc transform_schema;
    std::vector<std::unique_ptr<io::IFileWatcher>> watchers;
    std::vector<openbof::detail::editor::DrawItem> draw_items;
    sim::WorldSnapshotBinary edit_snapshot{};
    bool has_edit_snapshot = false;
    core::u32 edit_module_schema = 0u;
    std::vector<core::byte> edit_module_bytes;
    bool has_edit_module_snapshot = false;
    std::map<std::string, std::set<std::string, std::less<>>, std::less<>> patched_domain_keys;

    core::Str game_module_path;
    core::Str shader_dir;
    openbof_editor_mode_t mode = OPENBOF_EDITOR_MODE_EDIT;
    core::u32 width = 0u;
    core::u32 height = 0u;
    core::f64 fixed_dt_sec = openbof::detail::editor::kDefaultFixedDtSec;
    core::f64 time_scale = 1.0;
    core::u64 tick_count = 0u;
    core::u64 game_reloads = 0u;
    core::u64 mod_reloads = 0u;
    core::u64 asset_reloads = 0u;
    core::u64 shader_reloads = 0u;
    core::u64 last_drained_log_seq = 0u;
    std::vector<openbof::detail::editor::SubsystemSlot> subsystems;
    std::map<std::string, std::string, std::less<>> state_domains;
    std::map<core::u64, std::string> entity_names;
    core::Str active_scene_json;
    core::Str last_script_result;
    openbof::detail::editor::FeedbackCueRecord last_feedback_cue{};
    core::u64 feedback_cue_count = 0u;
    core::Str last_reloaded_asset;

    openbof_editor_host(const openbof_editor_config_t& config, core::f64 resolved_dt);
    ~openbof_editor_host();

    openbof_editor_host(const openbof_editor_host&) = delete;
    openbof_editor_host& operator=(const openbof_editor_host&) = delete;

    void AddWatcher(core::StrView dir);
    void RegisterDirList(const char* const* dirs, core::usize count);
    [[nodiscard]] client::DevInspectorSnapshot InspectorSnapshot() const noexcept;
    [[nodiscard]] openbof_editor_status_t SetMode(core::u32 raw_mode);
    void RunSimTick(core::f64 dt_sec);
    [[nodiscard]] openbof_editor_status_t Tick(core::f64 dt_sec);
    [[nodiscard]] openbof_editor_status_t StepFrame();
    [[nodiscard]] openbof_editor_status_t HotReload(core::u32 flags);
    void CollectDrawItems(const sim::RenderFrameOutput& frame);
    void RenderIntoRgba(core::u8* out_rgba);
    [[nodiscard]] core::Str FormatPendingLogs(core::u64& out_high_seq) const;
    void RegisterSessionCommands();
    void RegisterEntityCommands();
    void RegisterCommands();
};
