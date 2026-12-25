#include <engine/client/dev_inspector.hpp>
#include <engine/core/memory/memory_context.hpp>

#include "dev_inspector_internal.hpp"
#include "overlay_draw.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace client {

namespace {

using detail::FormatBytes;
using detail::PushLabel;
using detail::PushQuad;
using sim::RenderFrameOutput;

constexpr Vec4 kPanelBg{0.03f, 0.045f, 0.07f, 0.88f};
constexpr Vec4 kPanelBorder{0.28f, 0.62f, 0.90f, 0.78f};
constexpr Vec4 kHeaderBg{0.07f, 0.13f, 0.21f, 0.95f};
constexpr Vec4 kAccent{0.35f, 0.78f, 1.0f, 1.0f};
constexpr Vec4 kTextHeader{0.94f, 0.97f, 1.0f, 1.0f};
constexpr Vec4 kTextBody{0.84f, 0.90f, 0.96f, 1.0f};
constexpr Vec4 kTextError{1.0f, 0.50f, 0.45f, 1.0f};
constexpr usize kLineFormatBufferBytes = 160u;
constexpr usize kSummaryEntityLimit = 6u;
constexpr usize kDetailEntityLimit = 8u;
constexpr f32 kBorderThickness = 0.002f;
constexpr f32 kAccentBarH = 0.003f;
constexpr f32 kPanelPadX = 0.01f;
constexpr f32 kHeaderTextOffsetY = 0.007f;
constexpr f32 kHeaderTextH = 0.022f;
constexpr f32 kBodyTopPadY = 0.008f;

[[nodiscard]] Str FormatFrameTimingLine(const DevFrameStats& s) {
    char buf[kLineFormatBufferBytes]{};
    std::snprintf(buf, sizeof(buf), "fps=%.1f last=%.2fms avg=%.2f min=%.2f p95=%.2f max=%.2f", s.fps, s.last_ms,
                  s.avg_ms, s.min_ms, s.p95_ms, s.max_ms);
    return Str{buf};
}

[[nodiscard]] Str FormatPrimLine(const DevFrameStats& s, bool paused) {
    char buf[kLineFormatBufferBytes]{};
    std::snprintf(buf, sizeof(buf), "ticks=%u quads=%llu tris=%llu labels=%llu images=%llu %s", s.sim_ticks,
                  static_cast<unsigned long long>(s.quads), static_cast<unsigned long long>(s.tris),
                  static_cast<unsigned long long>(s.labels), static_cast<unsigned long long>(s.images),
                  paused ? "[PAUSED]" : "[LIVE]");
    return Str{buf};
}

} // namespace

void DevInspector::AppendSummaryLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    const DevFrameStats fs = FrameStats();
    lines.push_back(FormatFrameTimingLine(fs));
    lines.push_back(FormatPrimLine(fs, snapshot.paused));
    lines.push_back(FormatMemorySummary(snapshot));
    lines.push_back(FormatEntitiesSummary(snapshot, kSummaryEntityLimit));
    lines.push_back(FormatReloadSummary(snapshot));
    char aux_buf[kLineFormatBufferBytes]{};
    std::snprintf(aux_buf, sizeof(aux_buf), "audio=%u/24 rev=%s fg_passes=%u vm_ops=%llu flags=%u",
                  snapshot.audio_meter.active_voices, snapshot.audio_meter.reverb_enabled ? "ON" : "OFF",
                  snapshot.frame_graph_pass_count, static_cast<unsigned long long>(snapshot.vm_opcode_count),
                  snapshot.watched_flag_count);
    lines.emplace_back(aux_buf);
    if (snapshot.golden_diff_active) {
        char diff_buf[kLineFormatBufferBytes]{};
        std::snprintf(diff_buf, sizeof(diff_buf), "golden_diff PSNR=%.1fdB diff=%.2f%%", snapshot.golden_psnr_db,
                      snapshot.golden_diff_pct);
        lines.emplace_back(diff_buf);
    }
}

void DevInspector::AppendFrameLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    const DevFrameStats fs = FrameStats();
    lines.push_back("samples=" + std::to_string(fs.sample_count) + " / " + std::to_string(kFrameHistoryCapacity));
    lines.push_back(FormatFrameTimingLine(fs));
    lines.push_back(FormatPrimLine(fs, snapshot.paused));
}

void DevInspector::AppendMemoryLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) {
    if (snapshot.world) {
        const core::MemoryTelemetry mem = snapshot.world->Memory().Telemetry();
        lines.push_back("frame_arena used=" + FormatBytes(mem.frame_used) +
                        " commit=" + FormatBytes(mem.frame_committed) + " hw=" + FormatBytes(mem.frame_high_water));
        lines.push_back("scene_arena gen=" + std::to_string(mem.scene_generation) +
                        " used=" + FormatBytes(mem.scene_used) + " commit=" + FormatBytes(mem.scene_committed));
        lines.push_back("tlsf_pool used=" + FormatBytes(mem.tlsf_used) + " cap=" + FormatBytes(mem.tlsf_capacity) +
                        " blocks=" + std::to_string(mem.tlsf_live_blocks));
    }
    if (snapshot.assets) {
        lines.push_back("assets resident=" + std::to_string(snapshot.assets->ResidentCount()) +
                        " dispatches=" + std::to_string(snapshot.assets->DispatchCount()) +
                        " invalidations=" + std::to_string(snapshot.assets->InvalidationCount()));
    }
}

void DevInspector::AppendEntityLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    if (!snapshot.world) {
        lines.emplace_back("no SimWorld attached");
        return;
    }
    const auto& world = *snapshot.world;
    lines.push_back(FormatEntitiesSummary(snapshot, kDetailEntityLimit));
    const auto dyn_ids = world.DynamicStorage().ComponentIds();
    const usize max_pools = std::min<usize>(dyn_ids.size(), 4u);
    for (usize i = 0u; i < max_pools; ++i) {
        const auto* schema = world.DynamicStorage().FindSchema(dyn_ids[i]);
        const Str name = (schema && !schema->name.empty()) ? schema->name : Str{"<anon>"};
        lines.push_back("pool " + name + " count=" + std::to_string(world.DynamicStorage().Count(dyn_ids[i])));
    }
    lines.push_back(FormatEntityDetail(snapshot, m_selected_entity));
}

void DevInspector::AppendReloadLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    lines.push_back(FormatReloadSummary(snapshot));
    if (!snapshot.game_path.empty()) {
        lines.push_back("module: " + Str(snapshot.game_path));
    }
    const auto evs = ReloadEvents();
    for (const auto& ev : evs) {
        Str line = "#" + std::to_string(ev.sequence) + " [" + ev.channel + "] " + (ev.ok ? "OK" : "FAIL");
        if (!ev.detail.empty()) line += " " + ev.detail;
        lines.push_back(std::move(line));
    }
}

void DevInspector::BuildLines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    switch (m_tab) {
    case DevInspectorTab::Off:
        return;
    case DevInspectorTab::Summary:
        AppendSummaryLines(snapshot, lines);
        break;
    case DevInspectorTab::Frame:
        AppendFrameLines(snapshot, lines);
        break;
    case DevInspectorTab::Memory:
        AppendMemoryLines(snapshot, lines);
        break;
    case DevInspectorTab::Entities:
        AppendEntityLines(snapshot, lines);
        break;
    case DevInspectorTab::Reload:
        AppendReloadLines(snapshot, lines);
        break;
    }
}

void DevInspector::Draw(RenderFrameOutput& frame, const DevInspectorSnapshot& snapshot, u32 width, u32 height) {
    if (m_tab == DevInspectorTab::Off || width == 0u || height == 0u) return;
    if (m_lent) Reclaim(frame);

    std::vector<Str> lines;
    BuildLines(snapshot, lines);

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

    PushQuad(frame, kPanelX - kBorderThickness, kPanelY - kBorderThickness, kPanelW + 2.0f * kBorderThickness,
             panel_h + 2.0f * kBorderThickness, kPanelBorder, kDevInspectorBackdropLayer);
    PushQuad(frame, kPanelX, kPanelY, kPanelW, panel_h, kPanelBg, kDevInspectorShapeLayer);
    PushQuad(frame, kPanelX, kPanelY, kPanelW, kHeaderH, kHeaderBg, kDevInspectorShapeLayer);
    PushQuad(frame, kPanelX, kPanelY, kPanelW, kAccentBarH, kAccent, kDevInspectorShapeLayer);

    const Str title = "DEV INSPECTOR [" + Str(DevInspectorTabName(m_tab)) + "] (F11)";
    PushLabel(frame, kPanelX + kPanelPadX, kPanelY + kHeaderTextOffsetY, kHeaderTextH, title, kTextHeader,
              kDevInspectorLabelLayer);

    f32 y = kPanelY + kHeaderH + kBodyTopPadY;
    for (Str& line : lines) {
        if (y + kLineH > kPanelY + panel_h) break;
        const bool is_err = line.contains("FAIL") || line.contains("shader_err=");
        PushLabel(frame, kPanelX + kPanelPadX, y, kLineH, std::move(line), is_err ? kTextError : kTextBody,
                  kDevInspectorLabelLayer);
        y += kLineStep;
    }

    m_lent_quad_count = frame.quads.size() - q0;
    m_lent_label_count = frame.labels.size() - l0;
    m_lent = m_lent_quad_count > 0u || m_lent_label_count > 0u;
}

void DevInspector::Reclaim(RenderFrameOutput& frame) noexcept {
    detail::ReclaimOverlay(frame, m_lent, m_lent_quad_count, m_lent_label_count, kDevInspectorLayerBase);
}

} // namespace client
