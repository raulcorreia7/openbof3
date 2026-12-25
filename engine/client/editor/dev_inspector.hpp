#pragma once

// Game-agnostic developer telemetry inspector rendered into RenderFrameOutput overlays.

#include <engine/client/audio.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/world.hpp>

#include <array>
#include <vector>

namespace client {

using core::AssetSystem;
using core::f64;
using core::Opt;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

inline constexpr u32 kDevInspectorLayerBase = 9000u;
inline constexpr u32 kDevInspectorBackdropLayer = kDevInspectorLayerBase;
inline constexpr u32 kDevInspectorShapeLayer = kDevInspectorLayerBase + 1u;
inline constexpr u32 kDevInspectorLabelLayer = kDevInspectorLayerBase + 2u;

enum class DevInspectorTab : u8 {
    Off = 0,
    Summary,
    Frame,
    Memory,
    Entities,
    Reload,
};

struct DevReloadEvent {
    Str channel;
    u64 sequence = 0u;
    bool ok = true;
    Str detail;
};

struct DevFrameStats {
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
};

struct DevInspectorSnapshot {
    const sim::SimWorld* world = nullptr;
    const core::AssetSystem* assets = nullptr;
    u64 game_generation = 0u;
    StrView game_path{};
    u64 game_reloads = 0u;
    u64 mod_reloads = 0u;
    u64 asset_reloads = 0u;
    u64 shader_reloads = 0u;
    StrView last_shader_error{};
    bool paused = false;
    u32 selected_entity = 0u;
    AudioMeterSnapshot audio_meter{};
    u32 frame_graph_pass_count = 0u;
    u64 vm_opcode_count = 0u;
    u32 watched_flag_count = 0u;
    bool golden_diff_active = false;
    f64 golden_psnr_db = 0.0;
    f64 golden_diff_pct = 0.0;
};

[[nodiscard]] StrView DevInspectorTabName(DevInspectorTab tab) noexcept;
[[nodiscard]] Opt<DevInspectorTab> ParseDevInspectorTab(StrView name) noexcept;

class DevInspector {
public:
    static constexpr usize kFrameHistoryCapacity = 120u;
    static constexpr usize kReloadEventCapacity = 8u;
    static constexpr usize kDefaultEntitySummaryLimit = 8u;

    DevInspector() = default;

    [[nodiscard]] DevInspectorTab Tab() const noexcept { return m_tab; }
    [[nodiscard]] bool IsOpen() const noexcept { return m_tab != DevInspectorTab::Off; }
    void SetTab(DevInspectorTab tab) noexcept { m_tab = tab; }
    void CycleTab() noexcept;

    void SetSelectedEntity(u32 index) noexcept { m_selected_entity = index; }
    [[nodiscard]] u32 SelectedEntity() const noexcept { return m_selected_entity; }

    void RecordFrame(f64 frame_ms, u32 sim_ticks, usize quads, usize tris, usize labels, usize images) noexcept;
    void RecordReloadEvent(StrView channel, bool ok, StrView detail = {});

    [[nodiscard]] DevFrameStats FrameStats() const noexcept;
    [[nodiscard]] std::vector<DevReloadEvent> ReloadEvents() const;
    [[nodiscard]] static Str FormatMemorySummary(const DevInspectorSnapshot& snapshot);
    [[nodiscard]] static Str FormatEntitiesSummary(const DevInspectorSnapshot& snapshot,
                                                   usize limit = kDefaultEntitySummaryLimit);
    [[nodiscard]] static Str FormatEntityDetail(const DevInspectorSnapshot& snapshot, u32 entity_index);
    [[nodiscard]] static Str FormatReloadSummary(const DevInspectorSnapshot& snapshot);

    // Appends inspector overlay quads and labels when open. Zero work/allocations when Off.
    void Draw(sim::RenderFrameOutput& frame, const DevInspectorSnapshot& snapshot, u32 width, u32 height);
    // Reclaims quads and labels appended by the most recent draw().
    void Reclaim(sim::RenderFrameOutput& frame) noexcept;

private:
    struct FrameSample {
        f64 frame_ms = 0.0;
        u32 sim_ticks = 0u;
        usize quads = 0u;
        usize tris = 0u;
        usize labels = 0u;
        usize images = 0u;
    };

    void BuildLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;
    void AppendSummaryLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;
    void AppendFrameLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;
    static void AppendMemoryLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines);
    void AppendEntityLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;
    void AppendReloadLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;

    DevInspectorTab m_tab = DevInspectorTab::Off;
    u32 m_selected_entity = 0u;
    std::array<FrameSample, kFrameHistoryCapacity> m_frames{};
    usize m_frame_head = 0u;
    usize m_frame_count = 0u;
    std::array<DevReloadEvent, kReloadEventCapacity> m_events{};
    usize m_event_head = 0u;
    usize m_event_count = 0u;
    u64 m_event_sequence = 0u;
    usize m_lent_quad_count = 0u;
    usize m_lent_label_count = 0u;
    bool m_lent = false;
};

} // namespace client
