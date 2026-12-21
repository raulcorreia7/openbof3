#include <engine/client/mod_menu_view.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::hash_str64;
using engine::core::Str;
using engine::core::StrView;
using engine::sim::BlendMode;
using engine::sim::LuauOptionKind;
using engine::sim::RenderFrameOutput;
using engine::sim::RenderLabel;
using engine::sim::RenderQuad2D;

namespace detail {

namespace {

constexpr u32 kBackdropLayer = kModMenuBackdropLayer;
constexpr u32 kShapeLayer = kModMenuShapeLayer;
constexpr u32 kLabelLayer = kModMenuLabelLayer;

constexpr Vec4 kScrim{0.015f, 0.020f, 0.030f, 0.86f};
constexpr Vec4 kShadow{0.0f, 0.0f, 0.0f, 0.45f};
constexpr Vec4 kPanelBorder{0.40f, 0.48f, 0.62f, 0.68f};
constexpr Vec4 kPanelFill{0.045f, 0.055f, 0.075f, 0.97f};
constexpr Vec4 kHeaderFill{0.075f, 0.095f, 0.130f, 0.95f};
constexpr Vec4 kAccent{0.95f, 0.72f, 0.30f, 1.0f};
constexpr Vec4 kAccentSoft{0.95f, 0.78f, 0.48f, 0.92f};
constexpr Vec4 kSelectionFill{0.16f, 0.21f, 0.30f, 0.96f};
constexpr Vec4 kDivider{0.30f, 0.35f, 0.44f, 0.45f};
constexpr Vec4 kStatusFill{0.10f, 0.125f, 0.17f, 0.90f};
constexpr Vec4 kStatusText{1.0f, 0.86f, 0.50f, 1.0f};
constexpr Vec4 kTextPrimary{0.95f, 0.96f, 0.98f, 1.0f};
constexpr Vec4 kTextRow{0.86f, 0.89f, 0.94f, 1.0f};
constexpr Vec4 kTextSecondary{0.70f, 0.74f, 0.80f, 1.0f};
constexpr Vec4 kTextMuted{0.56f, 0.60f, 0.68f, 1.0f};
constexpr Vec4 kTextValue{0.86f, 0.90f, 0.96f, 1.0f};
constexpr Vec4 kTextAccent{1.0f, 0.88f, 0.60f, 1.0f};

struct DrawSurface {
    std::vector<RenderQuad2D>& quads;
    std::vector<RenderLabel>& labels;
    f32 width;
    f32 height;

    void quad(f32 x, f32 y, f32 w, f32 h, Vec4 color, u32 layer) const {
        if (w <= 0.0f || h <= 0.0f) return;
        const f32 x0 = std::clamp(x, 0.0f, width);
        const f32 y0 = std::clamp(y, 0.0f, height);
        const f32 x1 = std::clamp(x + w, 0.0f, width);
        const f32 y1 = std::clamp(y + h, 0.0f, height);
        if (x1 <= x0 || y1 <= y0) return;

        RenderQuad2D out;
        out.x = x0 / width;
        out.y = y0 / height;
        out.w = (x1 - x0) / width;
        out.h = (y1 - y0) / height;
        out.rgba = color;
        out.depth = 0.0f;
        out.layer = layer;
        out.blend = BlendMode::Alpha;
        quads.push_back(out);
    }

    void label(f32 x, f32 y, f32 font_px, StrView text, Vec4 color, u32 layer) const {
        if (text.empty() || font_px <= 0.0f) return;
        const f32 clamped_font = std::min(font_px, height);
        const f32 x_px = std::clamp(x, 0.0f, width);
        const f32 y_px = std::clamp(y, 0.0f, std::max(0.0f, height - clamped_font));

        RenderLabel out;
        out.x = std::clamp(x_px / width, 0.0f, 1.0f);
        out.height = std::clamp(clamped_font / height, 0.0f, 1.0f);
        out.y = std::clamp(y_px / height, 0.0f, std::max(0.0f, 1.0f - out.height));
        out.text = Str(text);
        out.rgba = color;
        out.layer = layer;
        labels.push_back(std::move(out));
    }

    void fitted_label(f32 x, f32 y, f32 font_px, StrView text, f32 max_width, Vec4 color, u32 layer) const {
        if (max_width <= 0.0f) return;
        const Str fitted = fit_text(text, max_width, font_px);
        if (fitted.empty()) return;
        label(x, y, font_px, fitted, color, layer);
    }
};

struct RowLayout {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
    f32 font_px = 0.0f;
    f32 pad = 0.0f;
    f32 scale = 1.0f;
    f32 separator_y = 0.0f;
    bool separator = false;
};

StrView row_value_text(const ModMenuRow& row) noexcept {
    switch (row.kind) {
    case LuauOptionKind::Submenu:
    case LuauOptionKind::Section:
        return "Page";
    case LuauOptionKind::Action:
        return "Run";
    case LuauOptionKind::Toggle:
    case LuauOptionKind::Choice:
    case LuauOptionKind::Integer:
    case LuauOptionKind::Slider:
        return row.editable ? StrView{row.value_label} : StrView{};
    }
    return {};
}

Vec4 row_label_color(const ModMenuRow& row) noexcept {
    if (row.selected || row.editing) return kTextPrimary;
    if (row.kind == LuauOptionKind::Section) return kAccentSoft;
    if (row.editable || row.kind == LuauOptionKind::Action || row.kind == LuauOptionKind::Submenu) return kTextRow;
    return kTextSecondary;
}

Vec4 row_value_color(const ModMenuRow& row) noexcept {
    if (row.editing) return kAccentSoft;
    if (row.selected) return kTextAccent;
    if (row.editable) return kTextValue;
    return kTextSecondary;
}

void draw_row_chrome(const DrawSurface& surface, const ModMenuRow& row, const RowLayout& layout, f32 content_left,
                     f32 inner_w, f32 text_y) {
    if (row.selected) {
        surface.quad(layout.x, layout.y, layout.w, layout.h, kSelectionFill, kShapeLayer);
        surface.quad(layout.x, layout.y, std::max(2.0f, 3.0f * layout.scale), layout.h, kAccent, kShapeLayer);
    }
    if (layout.separator) {
        const f32 sep_h = std::max(1.0f, std::round(layout.scale));
        surface.quad(content_left, layout.separator_y - sep_h * 0.5f, inner_w, sep_h, kDivider, kShapeLayer);
    }
    if (row.selected) surface.label(content_left, text_y, layout.font_px, ">", kAccent, kLabelLayer);
}

void draw_row_text(const DrawSurface& surface, const ModMenuRow& row, const RowLayout& layout, f32 content_left,
                   f32 content_right, f32 inner_w, f32 text_y) {
    const f32 marker_w = layout.font_px * 0.86f;
    const f32 label_x = content_left + marker_w;
    const StrView raw_value = row_value_text(row);
    Str value_text;
    f32 value_w = 0.0f;
    if (!raw_value.empty() && inner_w > 0.0f) {
        value_text = fit_text(raw_value, inner_w * 0.42f, layout.font_px);
        value_w = measure_text(value_text, layout.font_px);
    }
    const f32 value_gap = value_w > 0.0f ? std::max(2.0f, layout.font_px * 0.45f) : 0.0f;
    const f32 label_max = std::max(0.0f, inner_w - marker_w - value_w - value_gap);

    surface.fitted_label(label_x, text_y, layout.font_px, row.label, label_max, row_label_color(row), kLabelLayer);
    if (value_w <= 0.0f) return;

    const f32 value_x = std::max(label_x, content_right - value_w);
    surface.label(value_x, text_y, layout.font_px, value_text, row_value_color(row), kLabelLayer);
}

void draw_row(const DrawSurface& surface, const ModMenuRow& row, const RowLayout& layout) {
    const f32 content_left = layout.x + layout.pad;
    const f32 content_right = layout.x + layout.w - layout.pad;
    const f32 inner_w = std::max(0.0f, content_right - content_left);
    const f32 text_y = centered_text_y(layout.y + layout.h * 0.5f, layout.font_px);
    draw_row_chrome(surface, row, layout, content_left, inner_w, text_y);
    draw_row_text(surface, row, layout, content_left, content_right, inner_w, text_y);
}

Str make_badge(const ModMenuPage& page) {
    if (page.page_count > 1u) {
        const usize index = std::min(page.page_index, page.page_count - 1u) + 1u;
        return "Page " + std::to_string(index) + " / " + std::to_string(page.page_count);
    }
    if (page.total_rows == 0u) return {};
    return std::to_string(page.total_rows) + (page.total_rows == 1u ? " option" : " options");
}

void draw_backdrop(const DrawSurface& surface, const DrawerMetrics& m) {
    surface.quad(0.0f, 0.0f, m.width, m.height, kScrim, kBackdropLayer);
    const f32 shadow_offset = std::max(1.0f, std::round(3.0f * m.scale));
    surface.quad(m.drawer_x + shadow_offset, m.drawer_y + shadow_offset, m.drawer_w, m.drawer_h, kShadow,
                 kBackdropLayer);
    surface.quad(m.drawer_x, m.drawer_y, m.drawer_w, m.drawer_h, kPanelBorder, kShapeLayer);
    surface.quad(m.px, m.py, m.pw, m.ph, kPanelFill, kShapeLayer);
    surface.quad(m.px, m.py, m.pw, m.accent_h, kAccent, kShapeLayer);
}

void draw_header_background(const DrawSurface& surface, const DrawerMetrics& m) {
    const f32 band_h = std::max(0.0f, m.cy0 + m.header_h - (m.py + m.accent_h));
    surface.quad(m.px, m.py + m.accent_h, m.pw, band_h, kHeaderFill, kShapeLayer);
    surface.quad(m.cx0, m.cy0 + m.header_h, m.cw, std::max(1.0f, std::round(m.scale)), kDivider, kShapeLayer);
}

void draw_header_text(const DrawSurface& surface, const DrawerMetrics& m, const ModMenuPage& page) {
    const f32 center_y = m.cy0 + m.header_h * 0.5f;
    const f32 title_y = centered_text_y(center_y, m.title_px);
    const StrView title = page.title.empty() ? StrView("Mods") : StrView(page.title);

    Str badge_text;
    f32 badge_w = 0.0f;
    if (const Str badge = make_badge(page); !badge.empty()) {
        Str fitted = fit_text(badge, m.cw * 0.55f, m.badge_px);
        badge_w = measure_text(fitted, m.badge_px);
        const f32 title_w = measure_text(title, m.title_px);
        if (title_w + m.gap + badge_w > m.cw) {
            fitted = fit_text(badge, std::max(0.0f, m.cw - title_w - m.gap), m.badge_px);
            badge_w = measure_text(fitted, m.badge_px);
        }
        badge_text = std::move(fitted);
    }
    if (badge_w > 0.0f) {
        surface.label(m.cx1 - badge_w, centered_text_y(center_y, m.badge_px), m.badge_px, badge_text, kTextSecondary,
                      kLabelLayer);
    }
    const f32 title_max = std::max(0.0f, m.cw - (badge_w > 0.0f ? badge_w + m.gap : 0.0f));
    surface.fitted_label(m.cx0, title_y, m.title_px, title, title_max, kTextPrimary, kLabelLayer);
}

void draw_footer(const DrawSurface& surface, const DrawerMetrics& m, f32 footer_top) {
    if (m.footer_h <= 0.0f) return;
    const f32 sep_h = std::max(1.0f, std::round(m.scale));
    surface.quad(m.cx0, footer_top - m.footer_gap * 0.5f, m.cw, sep_h, kDivider, kShapeLayer);
    for (usize i = 0u; i < m.hints.item_count; ++i) {
        const HintPlacement& item = m.hints.items[i];
        const f32 line_center = footer_top + (static_cast<f32>(item.line) + 0.5f) * m.hint_line_h;
        const Vec4 color = item.group ? kAccentSoft : kTextSecondary;
        surface.fitted_label(m.cx0 + item.x, centered_text_y(line_center, m.hint_px), m.hint_px, item.text,
                             item.max_width, color, kLabelLayer);
    }
}

void draw_status_band(const DrawSurface& surface, const DrawerMetrics& m, f32 status_top, StrView status) {
    const f32 bar_w = std::max(2.0f, std::round(2.5f * m.scale));
    surface.quad(m.cx0, status_top, m.cw, m.status_h, kStatusFill, kShapeLayer);
    surface.quad(m.cx0, status_top, bar_w, m.status_h, kAccentSoft, kShapeLayer);
    const f32 text_y = centered_text_y(status_top + m.status_h * 0.5f, m.status_px);
    surface.fitted_label(m.cx0 + m.row_pad, text_y, m.status_px, status, std::max(0.0f, m.cw - 2.0f * m.row_pad),
                         kStatusText, kLabelLayer);
}

void draw_empty_state(const DrawSurface& surface, const DrawerMetrics& m, f32 rows_top, f32 rows_avail) {
    const f32 empty_px = std::clamp(std::round(19.0f * m.scale), 9.0f, 26.0f);
    if (rows_avail < empty_px * 1.2f) return;

    const Str empty_text = fit_text("No options available", m.cw, empty_px);
    const f32 empty_w = measure_text(empty_text, empty_px);
    const f32 empty_x = m.cx0 + std::max(0.0f, (m.cw - empty_w) * 0.5f);
    const f32 empty_y = centered_text_y(rows_top + rows_avail * 0.5f, empty_px);
    surface.label(empty_x, empty_y, empty_px, empty_text, kTextMuted, kLabelLayer);
}

void draw_rows(const DrawSurface& surface, const DrawerMetrics& m, const ModMenuPage& page, f32 rows_top,
               f32 rows_avail) {
    if (page.rows.empty()) {
        draw_empty_state(surface, m, rows_top, rows_avail);
        return;
    }

    const f32 row_count = static_cast<f32>(page.rows.size());
    const f32 preferred_slot = std::clamp(std::round(46.0f * m.scale), 18.0f, 70.0f);
    const f32 slot = std::min(preferred_slot, rows_avail / row_count);
    const f32 base_gap = std::max(1.0f, std::round(2.0f * m.scale));
    const f32 row_gap = std::min(base_gap, slot * 0.15f);
    const f32 row_h = slot - row_gap;
    if (row_h <= 0.0f) return;

    const f32 row_font = std::min(std::clamp(std::round(20.0f * m.scale), 9.0f, 30.0f), row_h * 0.72f);
    for (usize i = 0u; i < page.rows.size(); ++i) {
        RowLayout layout;
        layout.x = m.cx0;
        layout.y = rows_top + static_cast<f32>(i) * slot + row_gap * 0.5f;
        layout.w = m.cw;
        layout.h = row_h;
        layout.font_px = row_font;
        layout.pad = m.row_pad;
        layout.scale = m.scale;
        layout.separator = i + 1u < page.rows.size();
        layout.separator_y = rows_top + static_cast<f32>(i + 1u) * slot;
        draw_row(surface, page.rows[i], layout);
    }
}

} // namespace

void build_mod_menu_draw_list(std::vector<RenderQuad2D>& quads, std::vector<RenderLabel>& labels,
                              const ModMenuPage& page, StrView status, u32 physical_width, u32 physical_height) {
    if (physical_width == 0u || physical_height == 0u) return;

    DrawerMetrics m;
    if (!init_metrics(static_cast<f32>(physical_width), static_cast<f32>(physical_height), m)) return;
    const bool has_status = !status.empty();
    fit_metrics(m, has_status);
    const DrawSurface surface{quads, labels, m.width, m.height};

    draw_backdrop(surface, m);
    draw_header_background(surface, m);

    const f32 rows_top = m.cy0 + m.header_h + m.gap;
    const f32 footer_top = m.cy1 - m.footer_h;
    const f32 above_footer = footer_top - (m.footer_h > 0.0f ? m.footer_gap : 0.0f);
    const f32 status_top = has_status ? above_footer - m.status_h : above_footer;
    const f32 rows_bottom = has_status ? status_top - m.gap : above_footer;
    const f32 rows_avail = std::max(0.0f, rows_bottom - rows_top);

    draw_header_text(surface, m, page);
    draw_footer(surface, m, footer_top);
    if (has_status) draw_status_band(surface, m, status_top, status);
    draw_rows(surface, m, page, rows_top, rows_avail);
}

} // namespace detail

void draw_mod_menu(RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
                   u32 physical_height) {
    std::vector<RenderQuad2D> quads;
    std::vector<RenderLabel> labels;
    detail::build_mod_menu_draw_list(quads, labels, page, status, physical_width, physical_height);
    frame.quads.insert(frame.quads.end(), quads.begin(), quads.end());
    for (RenderLabel& label : labels) frame.labels.push_back(std::move(label));
}

} // namespace engine::client
