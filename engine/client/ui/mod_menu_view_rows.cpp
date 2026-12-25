#include "mod_menu_view_surface.hpp"

#include <algorithm>
#include <cmath>

namespace client::detail {

namespace {

using sim::LuauOptionKind;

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

StrView RowValueText(const ModMenuRow& row) noexcept {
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

Vec4 RowLabelColor(const ModMenuRow& row) noexcept {
    if (row.selected || row.editing) return kTextPrimary;
    if (row.kind == LuauOptionKind::Section) return kAccentSoft;
    if (row.editable || row.kind == LuauOptionKind::Action || row.kind == LuauOptionKind::Submenu) return kTextRow;
    return kTextSecondary;
}

Vec4 RowValueColor(const ModMenuRow& row) noexcept {
    if (row.editing) return kAccentSoft;
    if (row.selected) return kTextAccent;
    if (row.editable) return kTextValue;
    return kTextSecondary;
}

void DrawRowChrome(const DrawSurface& surface, const ModMenuRow& row, const RowLayout& layout, f32 content_left,
                   f32 inner_w, f32 text_y) {
    if (row.selected) {
        constexpr f32 kSelectionBarBaseW = 3.0f;
        surface.Quad(layout.x, layout.y, layout.w, layout.h, kSelectionFill, kShapeLayer);
        surface.Quad(layout.x, layout.y, std::max(2.0f, kSelectionBarBaseW * layout.scale), layout.h, kAccent,
                     kShapeLayer);
    }
    if (layout.separator) {
        const f32 sep_h = std::max(1.0f, std::round(layout.scale));
        surface.Quad(content_left, layout.separator_y - sep_h * 0.5f, inner_w, sep_h, kDivider, kShapeLayer);
    }
    if (row.selected) surface.Label(content_left, text_y, layout.font_px, ">", kAccent, kLabelLayer);
}

void DrawRowText(const DrawSurface& surface, const ModMenuRow& row, const RowLayout& layout, f32 content_left,
                 f32 content_right, f32 inner_w, f32 text_y) {
    const f32 marker_w = layout.font_px * 0.86f;
    const f32 label_x = content_left + marker_w;
    const StrView raw_value = RowValueText(row);
    Str value_text;
    f32 value_w = 0.0f;
    if (!raw_value.empty() && inner_w > 0.0f) {
        constexpr f32 kMaxValueWidthRatio = 0.42f;
        value_text = FitText(raw_value, inner_w * kMaxValueWidthRatio, layout.font_px);
        value_w = MeasureText(value_text, layout.font_px);
    }
    const f32 value_gap = value_w > 0.0f ? std::max(2.0f, layout.font_px * 0.45f) : 0.0f;
    const f32 label_max = std::max(0.0f, inner_w - marker_w - value_w - value_gap);

    surface.FittedLabel(label_x, text_y, layout.font_px, row.label, label_max, RowLabelColor(row), kLabelLayer);
    if (value_w <= 0.0f) return;

    const f32 value_x = std::max(label_x, content_right - value_w);
    surface.Label(value_x, text_y, layout.font_px, value_text, RowValueColor(row), kLabelLayer);
}

void DrawRow(const DrawSurface& surface, const ModMenuRow& row, const RowLayout& layout) {
    const f32 content_left = layout.x + layout.pad;
    const f32 content_right = layout.x + layout.w - layout.pad;
    const f32 inner_w = std::max(0.0f, content_right - content_left);
    const f32 text_y = CenteredTextY(layout.y + layout.h * 0.5f, layout.font_px);
    DrawRowChrome(surface, row, layout, content_left, inner_w, text_y);
    DrawRowText(surface, row, layout, content_left, content_right, inner_w, text_y);
}

void DrawEmptyState(const DrawSurface& surface, const DrawerMetrics& m, f32 rows_top, f32 rows_avail) {
    const f32 empty_px = std::clamp(std::round(19.0f * m.scale), 9.0f, 26.0f);
    constexpr f32 kEmptyMinHeightRatio = 1.2f;
    if (rows_avail < empty_px * kEmptyMinHeightRatio) return;

    const Str empty_text = FitText("No options available", m.cw, empty_px);
    const f32 empty_w = MeasureText(empty_text, empty_px);
    const f32 empty_x = m.cx0 + std::max(0.0f, (m.cw - empty_w) * 0.5f);
    const f32 empty_y = CenteredTextY(rows_top + rows_avail * 0.5f, empty_px);
    surface.Label(empty_x, empty_y, empty_px, empty_text, kTextMuted, kLabelLayer);
}

} // namespace

void DrawRows(const DrawSurface& surface, const DrawerMetrics& m, const ModMenuPage& page, f32 rows_top,
              f32 rows_avail) {
    if (page.rows.empty()) {
        DrawEmptyState(surface, m, rows_top, rows_avail);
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
        DrawRow(surface, page.rows[i], layout);
    }
}

} // namespace client::detail
