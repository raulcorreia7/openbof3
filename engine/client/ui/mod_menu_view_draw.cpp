#include "mod_menu_view_surface.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace client {

using sim::RenderFrameOutput;
using sim::RenderLabel;
using sim::RenderQuad2D;

} // namespace client

namespace client::detail {

namespace {

Str MakeBadge(const ModMenuPage& page) {
    if (page.page_count > 1u) {
        const usize index = std::min(page.page_index, page.page_count - 1u) + 1u;
        return "Page " + std::to_string(index) + " / " + std::to_string(page.page_count);
    }
    if (page.total_rows == 0u) return {};
    return std::to_string(page.total_rows) + (page.total_rows == 1u ? " option" : " options");
}

void DrawBackdrop(const DrawSurface& surface, const DrawerMetrics& m) {
    surface.Quad(0.0f, 0.0f, m.width, m.height, kScrim, kBackdropLayer);
    const f32 shadow_offset = std::max(1.0f, std::round(3.0f * m.scale));
    surface.Quad(m.drawer_x + shadow_offset, m.drawer_y + shadow_offset, m.drawer_w, m.drawer_h, kShadow,
                 kBackdropLayer);
    surface.Quad(m.drawer_x, m.drawer_y, m.drawer_w, m.drawer_h, kPanelBorder, kShapeLayer);
    surface.Quad(m.px, m.py, m.pw, m.ph, kPanelFill, kShapeLayer);
    surface.Quad(m.px, m.py, m.pw, m.accent_h, kAccent, kShapeLayer);
}

void DrawHeaderBackground(const DrawSurface& surface, const DrawerMetrics& m) {
    const f32 band_h = std::max(0.0f, m.cy0 + m.header_h - (m.py + m.accent_h));
    surface.Quad(m.px, m.py + m.accent_h, m.pw, band_h, kHeaderFill, kShapeLayer);
    surface.Quad(m.cx0, m.cy0 + m.header_h, m.cw, std::max(1.0f, std::round(m.scale)), kDivider, kShapeLayer);
}

void DrawHeaderText(const DrawSurface& surface, const DrawerMetrics& m, const ModMenuPage& page) {
    const f32 center_y = m.cy0 + m.header_h * 0.5f;
    const f32 title_y = CenteredTextY(center_y, m.title_px);
    const StrView title = page.title.empty() ? StrView("Mods") : StrView(page.title);

    Str badge_text;
    f32 badge_w = 0.0f;
    if (const Str badge = MakeBadge(page); !badge.empty()) {
        constexpr f32 kMaxBadgeWidthRatio = 0.55f;
        Str fitted = FitText(badge, m.cw * kMaxBadgeWidthRatio, m.badge_px);
        badge_w = MeasureText(fitted, m.badge_px);
        const f32 title_w = MeasureText(title, m.title_px);
        if (title_w + m.gap + badge_w > m.cw) {
            fitted = FitText(badge, std::max(0.0f, m.cw - title_w - m.gap), m.badge_px);
            badge_w = MeasureText(fitted, m.badge_px);
        }
        badge_text = std::move(fitted);
    }
    if (badge_w > 0.0f) {
        surface.Label(m.cx1 - badge_w, CenteredTextY(center_y, m.badge_px), m.badge_px, badge_text, kTextSecondary,
                      kLabelLayer);
    }
    const f32 title_max = std::max(0.0f, m.cw - (badge_w > 0.0f ? badge_w + m.gap : 0.0f));
    surface.FittedLabel(m.cx0, title_y, m.title_px, title, title_max, kTextPrimary, kLabelLayer);
}

void DrawFooter(const DrawSurface& surface, const DrawerMetrics& m, f32 footer_top) {
    if (m.footer_h <= 0.0f) return;
    const f32 sep_h = std::max(1.0f, std::round(m.scale));
    surface.Quad(m.cx0, footer_top - m.footer_gap * 0.5f, m.cw, sep_h, kDivider, kShapeLayer);
    for (usize i = 0u; i < m.hints.item_count; ++i) {
        const HintPlacement& item = m.hints.items[i];
        const f32 line_center = footer_top + (static_cast<f32>(item.line) + 0.5f) * m.hint_line_h;
        const Vec4 color = item.group ? kAccentSoft : kTextSecondary;
        surface.FittedLabel(m.cx0 + item.x, CenteredTextY(line_center, m.hint_px), m.hint_px, item.text, item.max_width,
                            color, kLabelLayer);
    }
}

void DrawStatusBand(const DrawSurface& surface, const DrawerMetrics& m, f32 status_top, StrView status) {
    const f32 bar_w = std::max(2.0f, std::round(2.5f * m.scale));
    surface.Quad(m.cx0, status_top, m.cw, m.status_h, kStatusFill, kShapeLayer);
    surface.Quad(m.cx0, status_top, bar_w, m.status_h, kAccentSoft, kShapeLayer);
    const f32 text_y = CenteredTextY(status_top + m.status_h * 0.5f, m.status_px);
    surface.FittedLabel(m.cx0 + m.row_pad, text_y, m.status_px, status, std::max(0.0f, m.cw - 2.0f * m.row_pad),
                        kStatusText, kLabelLayer);
}

} // namespace

void BuildModMenuDrawList(std::vector<RenderQuad2D>& quads, std::vector<RenderLabel>& labels, const ModMenuPage& page,
                          StrView status, u32 physical_width, u32 physical_height) {
    if (physical_width == 0u || physical_height == 0u) return;

    DrawerMetrics m;
    if (!InitMetrics(static_cast<f32>(physical_width), static_cast<f32>(physical_height), m)) return;
    const bool has_status = !status.empty();
    FitMetrics(m, has_status);
    const DrawSurface surface{quads, labels, m.width, m.height};

    DrawBackdrop(surface, m);
    DrawHeaderBackground(surface, m);

    const f32 rows_top = m.cy0 + m.header_h + m.gap;
    const f32 footer_top = m.cy1 - m.footer_h;
    const f32 above_footer = footer_top - (m.footer_h > 0.0f ? m.footer_gap : 0.0f);
    const f32 status_top = has_status ? above_footer - m.status_h : above_footer;
    const f32 rows_bottom = has_status ? status_top - m.gap : above_footer;
    const f32 rows_avail = std::max(0.0f, rows_bottom - rows_top);

    DrawHeaderText(surface, m, page);
    DrawFooter(surface, m, footer_top);
    if (has_status) DrawStatusBand(surface, m, status_top, status);
    DrawRows(surface, m, page, rows_top, rows_avail);
}

} // namespace client::detail

namespace client {

void DrawModMenu(RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
                 u32 physical_height) {
    std::vector<RenderQuad2D> quads;
    std::vector<RenderLabel> labels;
    detail::BuildModMenuDrawList(quads, labels, page, status, physical_width, physical_height);
    frame.quads.insert(frame.quads.end(), quads.begin(), quads.end());
    for (RenderLabel& label : labels) frame.labels.push_back(std::move(label));
}

} // namespace client
