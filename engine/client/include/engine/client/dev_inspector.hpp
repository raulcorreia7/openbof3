#pragma once

// Game-agnostic developer telemetry inspector rendered into RenderFrameOutput overlays.

#include <engine/core/asset_store.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/world.hpp>

#include <array>
#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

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
    const core::AssetStore* assets = nullptr;
    u64 game_generation = 0u;
    StrView game_path{};
    u64 game_reloads = 0u;
    u64 mod_reloads = 0u;
    u64 asset_reloads = 0u;
    u64 shader_reloads = 0u;
    StrView last_shader_error{};
    bool paused = false;
    u32 selected_entity = 0u;
};

[[nodiscard]] StrView dev_inspector_tab_name(DevInspectorTab tab) noexcept;
[[nodiscard]] Opt<DevInspectorTab> parse_dev_inspector_tab(StrView name) noexcept;

class DevInspector {
public:
    static constexpr usize kFrameHistoryCapacity = 120u;
    static constexpr usize kReloadEventCapacity = 8u;

    DevInspector() = default;

    [[nodiscard]] DevInspectorTab tab() const noexcept { return tab_; }
    [[nodiscard]] bool is_open() const noexcept { return tab_ != DevInspectorTab::Off; }
    void set_tab(DevInspectorTab tab) noexcept { tab_ = tab; }
    void cycle_tab() noexcept;

    void set_selected_entity(u32 index) noexcept { selected_entity_ = index; }
    [[nodiscard]] u32 selected_entity() const noexcept { return selected_entity_; }

    void record_frame(f64 frame_ms, u32 sim_ticks, usize quads, usize tris, usize labels, usize images) noexcept;
    void record_reload_event(StrView channel, bool ok, StrView detail = {});

    [[nodiscard]] DevFrameStats frame_stats() const noexcept;
    [[nodiscard]] std::vector<DevReloadEvent> reload_events() const;
    [[nodiscard]] static Str format_memory_summary(const DevInspectorSnapshot& snapshot);
    [[nodiscard]] static Str format_entities_summary(const DevInspectorSnapshot& snapshot, usize limit = 8u);
    [[nodiscard]] static Str format_entity_detail(const DevInspectorSnapshot& snapshot, u32 entity_index);
    [[nodiscard]] static Str format_reload_summary(const DevInspectorSnapshot& snapshot);

    // Appends inspector overlay quads and labels when open. Zero work/allocations when Off.
    void draw(sim::RenderFrameOutput& frame, const DevInspectorSnapshot& snapshot, u32 width, u32 height);
    // Reclaims quads and labels appended by the most recent draw().
    void reclaim(sim::RenderFrameOutput& frame) noexcept;

private:
    struct FrameSample {
        f64 frame_ms = 0.0;
        u32 sim_ticks = 0u;
        usize quads = 0u;
        usize tris = 0u;
        usize labels = 0u;
        usize images = 0u;
    };

    void build_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;
    void append_summary_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;
    void append_frame_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;
    static void append_memory_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines);
    void append_entity_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;
    void append_reload_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const;

    DevInspectorTab tab_ = DevInspectorTab::Off;
    u32 selected_entity_ = 0u;
    std::array<FrameSample, kFrameHistoryCapacity> frames_{};
    usize frame_head_ = 0u;
    usize frame_count_ = 0u;
    std::array<DevReloadEvent, kReloadEventCapacity> events_{};
    usize event_head_ = 0u;
    usize event_count_ = 0u;
    u64 event_sequence_ = 0u;
    usize lent_quad_count_ = 0u;
    usize lent_label_count_ = 0u;
    bool lent_ = false;
};

} // namespace engine::client
