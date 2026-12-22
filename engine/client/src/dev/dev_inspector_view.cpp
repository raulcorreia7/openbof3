#include <engine/base/memory_context.hpp>
#include <engine/client/dev_inspector.hpp>

#include "dev_inspector_internal.hpp"
#include "overlay_draw.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace client {

namespace {

using detail::format_bytes;
using detail::push_label;
using detail::push_quad;
using sim::RenderFrameOutput;

constexpr Vec4 kPanelBg{0.03f, 0.045f, 0.07f, 0.88f};
constexpr Vec4 kPanelBorder{0.28f, 0.62f, 0.90f, 0.78f};
constexpr Vec4 kHeaderBg{0.07f, 0.13f, 0.21f, 0.95f};
constexpr Vec4 kAccent{0.35f, 0.78f, 1.0f, 1.0f};
constexpr Vec4 kTextHeader{0.94f, 0.97f, 1.0f, 1.0f};
constexpr Vec4 kTextBody{0.84f, 0.90f, 0.96f, 1.0f};
constexpr Vec4 kTextError{1.0f, 0.50f, 0.45f, 1.0f};

[[nodiscard]] Str format_frame_timing_line(const DevFrameStats& s) {
    char buf[160]{};
    std::snprintf(buf, sizeof(buf), "fps=%.1f last=%.2fms avg=%.2f min=%.2f p95=%.2f max=%.2f", s.fps, s.last_ms,
                  s.avg_ms, s.min_ms, s.p95_ms, s.max_ms);
    return Str{buf};
}

[[nodiscard]] Str format_prim_line(const DevFrameStats& s, bool paused) {
    char buf[160]{};
    std::snprintf(buf, sizeof(buf), "ticks=%u quads=%llu tris=%llu labels=%llu images=%llu %s", s.sim_ticks,
                  static_cast<unsigned long long>(s.quads), static_cast<unsigned long long>(s.tris),
                  static_cast<unsigned long long>(s.labels), static_cast<unsigned long long>(s.images),
                  paused ? "[PAUSED]" : "[LIVE]");
    return Str{buf};
}

} // namespace

void DevInspector::append_summary_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    const DevFrameStats fs = frame_stats();
    lines.push_back(format_frame_timing_line(fs));
    lines.push_back(format_prim_line(fs, snapshot.paused));
    lines.push_back(format_memory_summary(snapshot));
    lines.push_back(format_entities_summary(snapshot, 6u));
    lines.push_back(format_reload_summary(snapshot));
}

void DevInspector::append_frame_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    const DevFrameStats fs = frame_stats();
    lines.push_back("samples=" + std::to_string(fs.sample_count) + " / " + std::to_string(kFrameHistoryCapacity));
    lines.push_back(format_frame_timing_line(fs));
    lines.push_back(format_prim_line(fs, snapshot.paused));
}

void DevInspector::append_memory_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) {
    if (snapshot.world) {
        const core::MemoryTelemetry mem = snapshot.world->memory().telemetry();
        lines.push_back("frame_arena used=" + format_bytes(mem.frame_used) +
                        " commit=" + format_bytes(mem.frame_committed) + " hw=" + format_bytes(mem.frame_high_water));
        lines.push_back("scene_arena gen=" + std::to_string(mem.scene_generation) +
                        " used=" + format_bytes(mem.scene_used) + " commit=" + format_bytes(mem.scene_committed));
        lines.push_back("tlsf_pool used=" + format_bytes(mem.tlsf_used) + " cap=" + format_bytes(mem.tlsf_capacity) +
                        " blocks=" + std::to_string(mem.tlsf_live_blocks));
    }
    if (snapshot.assets) {
        lines.push_back("assets resident=" + std::to_string(snapshot.assets->resident_count()) +
                        " dispatches=" + std::to_string(snapshot.assets->dispatch_count()) +
                        " invalidations=" + std::to_string(snapshot.assets->invalidation_count()));
    }
}

void DevInspector::append_entity_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    if (!snapshot.world) {
        lines.emplace_back("no SimWorld attached");
        return;
    }
    const auto& world = *snapshot.world;
    lines.push_back(format_entities_summary(snapshot, 8u));
    const auto dyn_ids = world.dynamic_storage().component_ids();
    const usize max_pools = std::min<usize>(dyn_ids.size(), 4u);
    for (usize i = 0u; i < max_pools; ++i) {
        const auto* schema = world.dynamic_storage().schema(dyn_ids[i]);
        const Str name = (schema && !schema->name.empty()) ? schema->name : Str{"<anon>"};
        lines.push_back("pool " + name + " count=" + std::to_string(world.dynamic_storage().count(dyn_ids[i])));
    }
    lines.push_back(format_entity_detail(snapshot, selected_entity_));
}

void DevInspector::append_reload_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    lines.push_back(format_reload_summary(snapshot));
    if (!snapshot.game_path.empty()) {
        lines.push_back("module: " + Str(snapshot.game_path));
    }
    const auto evs = reload_events();
    for (const auto& ev : evs) {
        Str line = "#" + std::to_string(ev.sequence) + " [" + ev.channel + "] " + (ev.ok ? "OK" : "FAIL");
        if (!ev.detail.empty()) line += " " + ev.detail;
        lines.push_back(std::move(line));
    }
}

void DevInspector::build_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    switch (tab_) {
    case DevInspectorTab::Off:
        return;
    case DevInspectorTab::Summary:
        append_summary_lines(snapshot, lines);
        break;
    case DevInspectorTab::Frame:
        append_frame_lines(snapshot, lines);
        break;
    case DevInspectorTab::Memory:
        append_memory_lines(snapshot, lines);
        break;
    case DevInspectorTab::Entities:
        append_entity_lines(snapshot, lines);
        break;
    case DevInspectorTab::Reload:
        append_reload_lines(snapshot, lines);
        break;
    }
}

void DevInspector::draw(RenderFrameOutput& frame, const DevInspectorSnapshot& snapshot, u32 width, u32 height) {
    if (tab_ == DevInspectorTab::Off || width == 0u || height == 0u) return;
    if (lent_) reclaim(frame);

    std::vector<Str> lines;
    build_lines(snapshot, lines);

    const usize q0 = frame.quads.size();
    const usize l0 = frame.labels.size();

    constexpr f32 kPanelX = 0.015f;
    constexpr f32 kPanelY = 0.02f;
    constexpr f32 kPanelW = 0.56f;
    constexpr f32 kHeaderH = 0.036f;
    constexpr f32 kLineH = 0.024f;
    constexpr f32 kLineStep = 0.029f;
    const f32 body_h = std::max(kLineStep, static_cast<f32>(lines.size()) * kLineStep + 0.016f);
    const f32 panel_h = std::min(0.46f, kHeaderH + body_h);

    push_quad(frame, kPanelX - 0.002f, kPanelY - 0.002f, kPanelW + 0.004f, panel_h + 0.004f, kPanelBorder,
              kDevInspectorBackdropLayer);
    push_quad(frame, kPanelX, kPanelY, kPanelW, panel_h, kPanelBg, kDevInspectorShapeLayer);
    push_quad(frame, kPanelX, kPanelY, kPanelW, kHeaderH, kHeaderBg, kDevInspectorShapeLayer);
    push_quad(frame, kPanelX, kPanelY, kPanelW, 0.003f, kAccent, kDevInspectorShapeLayer);

    const Str title = "DEV INSPECTOR [" + Str(dev_inspector_tab_name(tab_)) + "] (F11)";
    push_label(frame, kPanelX + 0.01f, kPanelY + 0.007f, 0.022f, title, kTextHeader, kDevInspectorLabelLayer);

    f32 y = kPanelY + kHeaderH + 0.008f;
    for (Str& line : lines) {
        if (y + kLineH > kPanelY + panel_h) break;
        const bool is_err = line.contains("FAIL") || line.contains("shader_err=");
        push_label(frame, kPanelX + 0.01f, y, kLineH, std::move(line), is_err ? kTextError : kTextBody,
                   kDevInspectorLabelLayer);
        y += kLineStep;
    }

    lent_quad_count_ = frame.quads.size() - q0;
    lent_label_count_ = frame.labels.size() - l0;
    lent_ = lent_quad_count_ > 0u || lent_label_count_ > 0u;
}

void DevInspector::reclaim(RenderFrameOutput& frame) noexcept {
    detail::reclaim_overlay(frame, lent_, lent_quad_count_, lent_label_count_, kDevInspectorLayerBase);
}

} // namespace client
