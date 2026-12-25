#pragma once

// Game-agnostic 4-dock in-engine Editor Workspace rendered into RenderFrameOutput overlays.

#include <engine/client/audio.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/snapshot.hpp>

#include <array>
#include <functional>
#include <vector>

namespace core {
class AssetSystem;
} // namespace core
namespace sim {
class GameHost;
class SimWorld;
} // namespace sim

namespace client {

using core::AssetSystem;
using core::byte;
using core::ByteSpan;
using core::f32;
using core::f64;
using core::i64;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec3;

inline constexpr u32 kEditorLayerBase = 9200u;
inline constexpr u32 kEditorBackdropLayer = kEditorLayerBase;
inline constexpr u32 kEditorPanelLayer = kEditorLayerBase + 1u;
inline constexpr u32 kEditorBorderLayer = kEditorLayerBase + 2u;
inline constexpr u32 kEditorAccentLayer = kEditorLayerBase + 3u;
inline constexpr u32 kEditorGizmoLayer = kEditorLayerBase + 4u;
inline constexpr u32 kEditorLabelLayer = kEditorLayerBase + 5u;
inline constexpr u32 kEditorLayerSpan = 10u;

inline constexpr std::array<f32, 5u> kEditorTimeScalePresets{0.25f, 0.5f, 1.0f, 2.0f, 4.0f};

enum class EditorPlayMode : u8 {
    Edit = 0,
    Playing,
    Paused,
    Stepping,
};

enum class EditorBottomTab : u8 {
    Console = 0,
    Project,
    Profiler,
    VmFlags,
};

struct EditorGizmoFlags {
    bool show_grid = true;
    bool show_bounds = true;
    bool show_camera_reticle = true;
    bool show_walkmesh = true;
    bool show_triggers = true;
};

struct FrameGraphPassTiming {
    StrView name{};
    f64 duration_ms = 0.0;
    u32 draw_calls = 0u;
};

struct VmOpcodeWatch {
    StrView opcode{};
    u64 pc = 0u;
    u64 exec_count = 0u;
};

struct FlagWatchEntry {
    StrView name{};
    i64 value = 0;
    bool dirty = false;
};

struct GoldenDiffStats {
    bool active = false;
    StrView golden_path{};
    f64 mae = 0.0;
    f64 psnr_db = 0.0;
    f64 diff_pct = 0.0;
    u32 max_channel_diff = 0u;
    f32 split_x = 0.5f;
};

inline constexpr f32 kDefaultEditorFreeCamPitch = 0.45f;
inline constexpr f32 kDefaultEditorFreeCamDistance = 12.0f;

struct EditorFreeCam {
    bool enabled = false;
    Vec3 target{0.0f, 0.0f, 0.0f};
    f32 yaw = 0.0f;
    f32 pitch = kDefaultEditorFreeCamPitch;
    f32 distance = kDefaultEditorFreeCamDistance;
};

struct EditorEnvironmentOverride {
    bool active = false;
    f32 time_of_day = sim::kDefaultNoonHours;
    u8 weather_kind = 0u;
    f32 weather_intensity = 0.0f;
    u8 tonemap = 0u;
    bool allow_widescreen = true;
    bool hd_lighting = false;
};

struct EditorFrameStats {
    usize sample_count = 0u;
    f64 last_ms = 0.0;
    f64 fps = 0.0;
    f64 avg_ms = 0.0;
    f64 min_ms = 0.0;
    f64 p95_ms = 0.0;
    f64 max_ms = 0.0;
    u32 sim_ticks = 0u;
    usize quads = 0u;
    usize tris = 0u;
    usize labels = 0u;
    usize images = 0u;
    usize world_meshes = 0u;
    usize world_sprites = 0u;
};

struct EditorSnapshot {
    const sim::SimWorld* world = nullptr;
    const sim::GameHost* host = nullptr;
    const core::AssetSystem* assets = nullptr;
    StrView game_path{};
    u64 game_generation = 0u;
    u64 game_reloads = 0u;
    u64 mod_reloads = 0u;
    u64 asset_reloads = 0u;
    u64 shader_reloads = 0u;
    StrView last_shader_error{};
    Span<const Str> asset_dirs{};
    Span<const Str> mod_dirs{};
    StrView shader_dir{};
    Span<const Str> log_lines{};
    StrView last_command_output{};
    StrView console_input{};
    AudioMeterSnapshot audio_meter{};
    Span<const FrameGraphPassTiming> frame_graph_passes{};
    Span<const VmOpcodeWatch> vm_opcodes{};
    Span<const FlagWatchEntry> flag_watches{};
    GoldenDiffStats golden_diff{};
};

struct EditorActions {
    std::function<void()> reload_game;
    std::function<void()> reload_mods;
    std::function<void()> reload_assets;
    std::function<void()> reload_shaders;
    std::function<Str(StrView)> exec_command;
};

enum class EditorActionId : u8 {
    None = 0,
    Play,
    Pause,
    Stop,
    Step,
    CycleTimeScale,
    ToggleGrid,
    ToggleBounds,
    ToggleCameraReticle,
    ToggleWalkmesh,
    ToggleTriggers,
    ToggleGoldenDiff,
    ToggleFreeCam,
    ReloadGame,
    ReloadMods,
    ReloadAssets,
    ReloadShaders,
    SelectTabConsole,
    SelectTabProject,
    SelectTabProfiler,
    SelectTabVmFlags,
    SelectEntity,
    CycleTimeOfDay,
    CycleWeatherKind,
    CycleWeatherIntensity,
    CycleTonemap,
    ToggleWidescreen,
    ToggleHdLighting,
};

struct EditorHitRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
    EditorActionId action = EditorActionId::None;
    u32 payload = 0u;
};

[[nodiscard]] StrView EditorPlayModeName(EditorPlayMode mode) noexcept;
[[nodiscard]] StrView EditorBottomTabName(EditorBottomTab tab) noexcept;
[[nodiscard]] Opt<EditorBottomTab> ParseEditorBottomTab(StrView name) noexcept;

class EditorWorkspace {
public:
    static constexpr usize kFrameHistoryCapacity = 120u;

    EditorWorkspace() = default;

    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
    void SetOpen(bool open) noexcept { m_open = open; }
    void Toggle() noexcept { m_open = !m_open; }

    [[nodiscard]] EditorPlayMode PlayMode() const noexcept { return m_play_mode; }
    [[nodiscard]] EditorBottomTab BottomTab() const noexcept { return m_bottom_tab; }
    void SetBottomTab(EditorBottomTab tab) noexcept { m_bottom_tab = tab; }

    [[nodiscard]] f32 TimeScale() const noexcept { return m_time_scale; }
    void SetTimeScale(f32 scale) noexcept;
    void CycleTimeScale() noexcept;

    [[nodiscard]] u32 SelectedEntity() const noexcept { return m_selected_entity; }
    void SetSelectedEntity(u32 index) noexcept { m_selected_entity = index; }
    [[nodiscard]] usize EntityScroll() const noexcept { return m_entity_scroll; }
    void SetEntityScroll(usize scroll) noexcept { m_entity_scroll = scroll; }

    [[nodiscard]] EditorGizmoFlags& Gizmos() noexcept { return m_gizmos; }
    [[nodiscard]] const EditorGizmoFlags& Gizmos() const noexcept { return m_gizmos; }
    void SetAllGizmos(bool enabled) noexcept;

    [[nodiscard]] bool GoldenDiffOverlay() const noexcept { return m_golden_diff_overlay; }
    void SetGoldenDiffOverlay(bool enabled) noexcept { m_golden_diff_overlay = enabled; }
    void ToggleGoldenDiffOverlay() noexcept { m_golden_diff_overlay = !m_golden_diff_overlay; }

    [[nodiscard]] static GoldenDiffStats ComputeGoldenPixelDiff(ByteSpan actual_rgba, ByteSpan golden_rgba, u32 width,
                                                                u32 height, std::vector<byte>* out_diff_rgba = nullptr);

    [[nodiscard]] EditorFreeCam& FreeCam() noexcept { return m_free_cam; }
    [[nodiscard]] const EditorFreeCam& FreeCam() const noexcept { return m_free_cam; }
    void SetFreeCamEnabled(bool enabled, const sim::RenderFrameOutput* seed_frame = nullptr) noexcept;

    [[nodiscard]] EditorEnvironmentOverride& Environment() noexcept { return m_env; }
    [[nodiscard]] const EditorEnvironmentOverride& Environment() const noexcept { return m_env; }
    void ClearEnvironmentOverride() noexcept { m_env.active = false; }

    [[nodiscard]] bool Play(sim::SimWorld& world, sim::GameHost* host);
    [[nodiscard]] bool Pause() noexcept;
    [[nodiscard]] bool Stop(sim::SimWorld& world, sim::GameHost* host);
    [[nodiscard]] bool Step(sim::SimWorld& world, sim::GameHost* host);
    [[nodiscard]] bool ConsumeStepTick() noexcept;
    [[nodiscard]] bool HasEditSnapshot() const noexcept { return m_has_world_snapshot || m_has_module_snapshot; }

    void RecordFrame(f64 frame_ms, u32 sim_ticks, const sim::RenderFrameOutput& frame) noexcept;
    [[nodiscard]] EditorFrameStats FrameStats() const noexcept;
    [[nodiscard]] f64 FrameHistorySampleMs(usize age_from_oldest) const noexcept;

    [[nodiscard]] bool HandleMouse(const MouseState& mouse, const sim::RenderFrameOutput& frame, sim::SimWorld* world,
                                   sim::GameHost* host, const EditorActions& actions);
    [[nodiscard]] Span<const EditorHitRect> HitRects() const noexcept { return m_hit_rects; }

    void ApplyCameraOverride(sim::RenderFrameOutput& frame) noexcept;
    void RestoreCameraOverride(sim::RenderFrameOutput& frame) noexcept;
    void ApplyEnvironmentOverride(sim::RenderFrameOutput& frame) noexcept;
    void RestoreEnvironmentOverride(sim::RenderFrameOutput& frame) noexcept;

    // Appends gizmo triangles and 4-dock editor panels when open. Zero work/allocations when closed.
    void Draw(sim::RenderFrameOutput& frame, const EditorSnapshot& snapshot, u32 width, u32 height);
    // Reclaims triangles, quads, and labels appended by Draw() and restores camera/environment overrides.
    void Reclaim(sim::RenderFrameOutput& frame) noexcept;

private:
    struct FrameSample {
        f64 frame_ms = 0.0;
        u32 sim_ticks = 0u;
        usize quads = 0u;
        usize tris = 0u;
        usize labels = 0u;
        usize images = 0u;
        usize world_meshes = 0u;
        usize world_sprites = 0u;
    };

    void CaptureEditSnapshot(sim::SimWorld& world, sim::GameHost* host);
    void RestoreEditSnapshot(sim::SimWorld& world, sim::GameHost* host);
    void SeedEnvironmentFromFrame(const sim::RenderFrameOutput& frame) noexcept;
    bool DispatchHitAction(const EditorHitRect& hit, const sim::RenderFrameOutput& frame, sim::SimWorld* world,
                           sim::GameHost* host, const EditorActions& actions);
    bool DispatchToggleAction(EditorActionId action, const sim::RenderFrameOutput& frame) noexcept;
    bool DispatchEnvAction(EditorActionId action, const sim::RenderFrameOutput& frame) noexcept;
    bool HandleViewportMouse(const MouseState& mouse, const sim::RenderFrameOutput& frame) noexcept;

    usize m_entity_scroll = 0u;
    usize m_frame_head = 0u;
    usize m_frame_count = 0u;
    usize m_lent_quad_count = 0u;
    usize m_lent_label_count = 0u;
    usize m_lent_tri_count = 0u;

    sim::WorldSnapshotBinary m_edit_world_snapshot{};
    std::vector<byte> m_edit_module_bytes;
    std::vector<EditorHitRect> m_hit_rects;

    sim::SceneCamera m_saved_camera{};
    std::array<FrameSample, kFrameHistoryCapacity> m_frames{};

    f32 m_time_scale = 1.0f;
    u32 m_selected_entity = 0u;
    u32 m_edit_module_schema = 0u;
    Vec2 m_prev_mouse_pos{0.5f, 0.5f};

    EditorEnvironmentOverride m_env{};
    EditorFreeCam m_free_cam{};
    sim::SceneEnvironment m_saved_environment{};

    bool m_open = false;
    EditorPlayMode m_play_mode = EditorPlayMode::Edit;
    EditorBottomTab m_bottom_tab = EditorBottomTab::Console;
    bool m_step_pending = false;
    bool m_has_world_snapshot = false;
    bool m_has_module_snapshot = false;
    bool m_camera_overridden = false;
    bool m_saved_allow_widescreen = true;
    bool m_env_overridden = false;
    bool m_orbiting = false;
    bool m_lent = false;
    bool m_golden_diff_overlay = false;
    EditorGizmoFlags m_gizmos{};
};

} // namespace client
