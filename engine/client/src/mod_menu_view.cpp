#include <engine/client/mod_menu_view.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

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

// The host places a label's baseline 0.85 em below its top, so the visual center sits near 0.57 em.
constexpr f32 kTextCenterOffset = 0.57f;
constexpr f32 kWidthScale = 1.04f;

struct CodepointStep {
    u32 codepoint = 0xFFFDu;
    usize length = 1u;
};

u32 byte_at(StrView text, usize offset) noexcept {
    return static_cast<u32>(static_cast<u8>(text[offset]));
}

CodepointStep decode_codepoint(StrView text, usize offset) noexcept {
    const u32 lead = byte_at(text, offset);
    if (lead < 0x80u) return {lead, 1u};

    usize length;
    u32 codepoint;
    if ((lead & 0xE0u) == 0xC0u) {
        length = 2u;
        codepoint = lead & 0x1Fu;
    } else if ((lead & 0xF0u) == 0xE0u) {
        length = 3u;
        codepoint = lead & 0x0Fu;
    } else if ((lead & 0xF8u) == 0xF0u) {
        length = 4u;
        codepoint = lead & 0x07u;
    } else {
        return {0xFFFDu, 1u};
    }

    if (offset + length > text.size()) return {0xFFFDu, 1u};
    for (usize i = 1u; i < length; ++i) {
        const u32 continuation = byte_at(text, offset + i);
        if ((continuation & 0xC0u) != 0x80u) return {0xFFFDu, 1u};
        codepoint = (codepoint << 6u) | (continuation & 0x3Fu);
    }
    return {codepoint, length};
}

f32 advance_em(u32 codepoint) noexcept {
    if (codepoint >= 0x1F000u) return 1.10f;
    if (codepoint >= 0x2E80u) return 1.00f;
    if (codepoint < 0x80u) {
        if (codepoint < 0x20u || codepoint == 0x7Fu) return 0.32f;
        const char ch = static_cast<char>(codepoint);
        if (ch == ' ' || ch == 'i' || ch == 'l' || ch == 'I' || ch == '.' || ch == ',' || ch == ':' || ch == ';' ||
            ch == '\'' || ch == '!' || ch == '|' || ch == '`')
            return 0.32f;
        if (ch == 'M' || ch == 'W' || ch == 'm' || ch == 'w' || ch == '@' || ch == '#' || ch == '%' || ch == '&')
            return 0.95f;
        if (ch >= 'A' && ch <= 'Z') return 0.72f;
        if (ch >= '0' && ch <= '9') return 0.62f;
        if (ch == '(' || ch == ')' || ch == '[' || ch == ']' || ch == '{' || ch == '}' || ch == '<' || ch == '>' ||
            ch == '/' || ch == '\\' || ch == '+' || ch == '-' || ch == '=' || ch == '_' || ch == '?')
            return 0.45f;
        return 0.58f;
    }
    if ((codepoint >= 0x0300u && codepoint <= 0x036Fu) || (codepoint >= 0x200Bu && codepoint <= 0x200Fu)) {
        return 0.0f;
    }
    return 0.62f;
}

f32 measure_text(StrView text, f32 font_px) noexcept {
    if (text.empty() || font_px <= 0.0f) return 0.0f;
    f32 em = 0.0f;
    for (usize i = 0; i < text.size();) {
        const CodepointStep step = decode_codepoint(text, i);
        em += advance_em(step.codepoint);
        i += step.length;
    }
    return em * font_px * kWidthScale;
}

void append_sanitized(Str& out, StrView text, usize offset, const CodepointStep& step) {
    if (step.codepoint < 0x20u || step.codepoint == 0x7Fu || (step.codepoint == 0xFFFDu && step.length == 1u)) {
        out.push_back(' ');
        return;
    }
    out.append(text.data() + offset, step.length);
}

Str fit_text(StrView text, f32 max_px, f32 font_px) {
    if (text.empty() || max_px <= 0.0f || font_px <= 0.0f) return {};

    const bool fits = measure_text(text, font_px) <= max_px;
    constexpr StrView ellipsis = "...";
    const f32 ellipsis_px = fits ? 0.0f : measure_text(ellipsis, font_px);
    if (!fits && max_px < ellipsis_px) return {};

    Str out;
    out.reserve(text.size() + (fits ? 0u : ellipsis.size()));
    f32 used = 0.0f;
    for (usize i = 0; i < text.size();) {
        const CodepointStep step = decode_codepoint(text, i);
        const f32 advance = advance_em(step.codepoint) * font_px * kWidthScale;
        if (!fits && used + advance + ellipsis_px > max_px) break;
        append_sanitized(out, text, i, step);
        used += advance;
        i += step.length;
    }
    if (!fits) out += ellipsis;
    return out;
}

f32 centered_text_y(f32 center_y, f32 font_px) noexcept {
    return center_y - font_px * kTextCenterOffset;
}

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

struct HintToken {
    StrView text;
    bool starts_group = false;
};

constexpr HintToken kHintTokens[] = {
    {"Keyboard:", true},
    {"Up/Down: Navigate", false},
    {"Enter: Edit/Apply", false},
    {"Left/Right: Adjust", false},
    {"Esc/X: Cancel/Back", false},
    {"Controller:", true},
    {"D-Pad: Navigate / Adjust", false},
    {"A: Edit/Apply", false},
    {"B: Back", false},
};

constexpr usize kHintTokenCount = std::size(kHintTokens);

struct HintPlacement {
    StrView text;
    f32 x = 0.0f;
    f32 max_width = 0.0f;
    usize line = 0u;
    bool group = false;
};

struct HintLayout {
    std::array<HintPlacement, kHintTokenCount> items{};
    usize item_count = 0u;
    usize line_count = 0u;
};

void place_hint(HintLayout& layout, const HintToken& token, f32 token_w, f32 max_width, f32 font_px, f32& cursor,
                usize& line, bool& line_empty) {
    const f32 gap = font_px * 1.15f;
    if (!line_empty && (token.starts_group || cursor + gap + token_w > max_width)) {
        ++line;
        cursor = 0.0f;
        line_empty = true;
    }
    const f32 x = line_empty ? 0.0f : cursor + gap;
    const f32 available = std::max(0.0f, max_width - x);
    layout.items[layout.item_count] = {token.text, x, std::min(token_w, available), line, token.starts_group};
    ++layout.item_count;
    cursor = x + token_w;
    line_empty = false;
}

HintLayout wrap_hints(f32 max_width, f32 font_px) noexcept {
    HintLayout layout;
    if (max_width <= 0.0f || font_px <= 0.0f) return layout;

    f32 cursor = 0.0f;
    usize line = 0u;
    bool line_empty = true;
    for (const HintToken& token : kHintTokens) {
        const f32 token_w = measure_text(token.text, font_px);
        place_hint(layout, token, token_w, max_width, font_px, cursor, line, line_empty);
    }
    layout.line_count = layout.item_count == 0u ? 0u : line + 1u;
    return layout;
}

struct DrawerMetrics {
    f32 width = 0.0f;
    f32 height = 0.0f;
    f32 scale = 1.0f;
    f32 margin = 0.0f;
    f32 drawer_x = 0.0f;
    f32 drawer_y = 0.0f;
    f32 drawer_w = 0.0f;
    f32 drawer_h = 0.0f;
    f32 px = 0.0f;
    f32 py = 0.0f;
    f32 pw = 0.0f;
    f32 ph = 0.0f;
    f32 pad = 0.0f;
    f32 cx0 = 0.0f;
    f32 cy0 = 0.0f;
    f32 cx1 = 0.0f;
    f32 cy1 = 0.0f;
    f32 cw = 0.0f;
    f32 ch = 0.0f;
    f32 gap = 0.0f;
    f32 row_pad = 0.0f;
    f32 title_px = 0.0f;
    f32 header_h = 0.0f;
    f32 badge_px = 0.0f;
    f32 status_px = 0.0f;
    f32 status_h = 0.0f;
    f32 hint_px = 0.0f;
    f32 hint_line_h = 0.0f;
    f32 footer_h = 0.0f;
    f32 footer_gap = 0.0f;
    f32 accent_h = 0.0f;
    HintLayout hints{};
};

bool init_metrics(f32 width, f32 height, DrawerMetrics& m) noexcept {
    m.width = width;
    m.height = height;
    m.scale = std::clamp(std::min(width / 640.0f, height / 720.0f), 0.45f, 1.80f);
    const f32 base_margin = std::round(std::min(width, height) * 0.022f);
    m.margin = std::min({std::max(4.0f, base_margin), width * 0.25f, height * 0.25f});
    const f32 available_w = std::max(0.0f, width - 2.0f * m.margin);
    const f32 available_h = std::max(0.0f, height - 2.0f * m.margin);
    if (available_w <= 1.0f || available_h <= 1.0f) return false;

    const bool compact = width < 760.0f || width < height * 1.15f;
    const f32 desired_w = compact ? available_w : std::clamp(width * 0.42f, 360.0f * m.scale, 620.0f);
    m.drawer_w = std::min(desired_w, available_w);
    if (m.drawer_w <= 1.0f) return false;
    m.drawer_x = compact ? m.margin : width - m.margin - m.drawer_w;
    m.drawer_y = m.margin;
    m.drawer_h = available_h;

    const f32 border = std::max(1.0f, std::round(1.5f * m.scale));
    m.px = m.drawer_x + border;
    m.py = m.drawer_y + border;
    m.pw = m.drawer_w - 2.0f * border;
    m.ph = m.drawer_h - 2.0f * border;
    if (m.pw <= 1.0f || m.ph <= 1.0f) return false;

    m.pad = std::min({std::clamp(std::round(14.0f * m.scale), 5.0f, 28.0f), m.pw * 0.12f, m.ph * 0.08f});
    m.cx0 = m.px + m.pad;
    m.cy0 = m.py + m.pad;
    m.cx1 = m.px + m.pw - m.pad;
    m.cy1 = m.py + m.ph - m.pad;
    m.cw = m.cx1 - m.cx0;
    m.ch = m.cy1 - m.cy0;
    if (m.cw <= 1.0f || m.ch <= 1.0f) return false;

    m.accent_h = std::min(std::max(2.0f, std::round(3.0f * m.scale)), m.ph * 0.25f);
    m.gap = std::clamp(std::round(8.0f * m.scale), 3.0f, 14.0f);
    m.row_pad = std::clamp(std::round(8.0f * m.scale), 4.0f, 14.0f);
    m.title_px = std::clamp(std::round(26.0f * m.scale), 10.0f, 42.0f);
    m.header_h = m.title_px * 1.65f;
    m.badge_px = std::clamp(std::round(15.0f * m.scale), 8.0f, 22.0f);
    m.status_px = std::clamp(std::round(14.0f * m.scale), 8.0f, 22.0f);
    m.hint_px = std::clamp(std::round(14.0f * m.scale), 8.0f, 20.0f);
    m.footer_gap = m.gap * 0.75f;
    return true;
}

f32 hint_height(usize lines, f32 font_px) noexcept {
    return static_cast<f32>(lines) * font_px * 1.42f;
}

f32 required_height(const DrawerMetrics& m, f32 header_h, f32 hint_px, usize hint_lines) noexcept {
    return header_h + hint_height(hint_lines, hint_px) + m.status_h + m.gap * 3.0f + 8.0f;
}

void fit_metrics(DrawerMetrics& m, bool has_status) noexcept {
    m.status_h = has_status ? m.status_px * 1.55f : 0.0f;
    m.hints = wrap_hints(m.cw, m.hint_px);
    while (m.hint_px > 7.0f) {
        if (required_height(m, m.header_h, m.hint_px, m.hints.line_count) <= m.ch) break;
        m.hint_px -= 1.0f;
        m.hints = wrap_hints(m.cw, m.hint_px);
    }
    while (m.title_px > 9.0f) {
        if (required_height(m, m.header_h, m.hint_px, m.hints.line_count) <= m.ch) break;
        m.title_px -= 1.0f;
        m.header_h = m.title_px * 1.65f;
    }
    m.hint_line_h = m.hint_px * 1.42f;
    m.footer_h = hint_height(m.hints.line_count, m.hint_px);
}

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

void build_draw_list(std::vector<RenderQuad2D>& quads, std::vector<RenderLabel>& labels, const ModMenuPage& page,
                     StrView status, u32 physical_width, u32 physical_height) {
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

} // namespace

void draw_mod_menu(RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
                   u32 physical_height) {
    std::vector<RenderQuad2D> quads;
    std::vector<RenderLabel> labels;
    build_draw_list(quads, labels, page, status, physical_width, physical_height);
    frame.quads.insert(frame.quads.end(), quads.begin(), quads.end());
    for (RenderLabel& label : labels) frame.labels.push_back(std::move(label));
}

void ModMenuView::invalidate() noexcept {
    valid_ = false;
    page_ = nullptr;
    revision_ = 0;
    if (lent_) return;
    quads_.clear();
    labels_.clear();
    label_hashes_.clear();
    status_.clear();
}

bool ModMenuView::label_tail_matches(const RenderFrameOutput& frame, usize start, usize count) const noexcept {
    if (labels_.size() != count || label_hashes_.size() != count) return false;
    for (usize i = 0; i < count; ++i) {
        const RenderLabel& live = frame.labels[start + i];
        const RenderLabel& cached = labels_[i];
        if (live.x != cached.x || live.y != cached.y || live.height != cached.height || live.layer != cached.layer ||
            live.rgba.r != cached.rgba.r || live.rgba.g != cached.rgba.g || live.rgba.b != cached.rgba.b ||
            live.rgba.a != cached.rgba.a ||
            hash_str64(StrView{live.text.data(), live.text.size()}) != label_hashes_[i]) {
            return false;
        }
    }
    return true;
}

bool ModMenuView::quad_tail_matches(const RenderFrameOutput& frame, usize start, usize count) const noexcept {
    if (quads_.size() != count) return false;
    for (usize i = 0; i < count; ++i) {
        const RenderQuad2D& live = frame.quads[start + i];
        const RenderQuad2D& cached = quads_[i];
        if (live.x != cached.x || live.y != cached.y || live.w != cached.w || live.h != cached.h ||
            live.depth != cached.depth || live.layer != cached.layer || live.blend != cached.blend ||
            live.rgba.r != cached.rgba.r || live.rgba.g != cached.rgba.g || live.rgba.b != cached.rgba.b ||
            live.rgba.a != cached.rgba.a) {
            return false;
        }
    }
    return true;
}

void ModMenuView::reclaim(RenderFrameOutput& frame) noexcept {
    if (!lent_) return;
    const usize label_count = lent_label_count_;
    const usize quad_count = lent_quad_count_;
    lent_ = false;
    lent_label_count_ = 0;
    lent_quad_count_ = 0;
    if (labels_.size() != label_count || quads_.size() != quad_count || frame.labels.size() < label_count ||
        frame.quads.size() < quad_count) {
        valid_ = false;
        return;
    }

    const usize label_start = frame.labels.size() - label_count;
    const usize quad_start = frame.quads.size() - quad_count;
    if (!label_tail_matches(frame, label_start, label_count) || !quad_tail_matches(frame, quad_start, quad_count)) {
        valid_ = false;
        return;
    }

    for (usize i = 0; i < label_count; ++i) labels_[i].text = std::move(frame.labels[label_start + i].text);
    if (label_count > 0u) frame.labels.resize(label_start);
    if (quad_count > 0u) frame.quads.resize(quad_start);
}

bool ModMenuView::matches_key(const ModMenuPage& page, StrView status, u32 physical_width,
                              u32 physical_height) const noexcept {
    return valid_ && page_ == &page && revision_ != 0 && revision_ == page.revision && width_ == physical_width &&
           height_ == physical_height && StrView{status_.data(), status_.size()} == status;
}

void ModMenuView::rebuild(const ModMenuPage& page, StrView status, u32 physical_width, u32 physical_height) {
    quads_.clear();
    labels_.clear();
    label_hashes_.clear();
    if (status.empty()) {
        status_.clear();
    } else if (StrView{status_.data(), status_.size()} != status) {
        status_.assign(status.data(), status.size());
    }
    build_draw_list(quads_, labels_, page, status, physical_width, physical_height);
    label_hashes_.reserve(labels_.size());
    for (const RenderLabel& label : labels_) {
        label_hashes_.push_back(hash_str64(StrView{label.text.data(), label.text.size()}));
    }
    page_ = &page;
    revision_ = page.revision;
    width_ = physical_width;
    height_ = physical_height;
    valid_ = true;
}

void ModMenuView::append_to(RenderFrameOutput& frame) {
    frame.quads.insert(frame.quads.end(), quads_.begin(), quads_.end());
    for (RenderLabel& label : labels_) frame.labels.push_back(std::move(label));
    lent_label_count_ = labels_.size();
    lent_quad_count_ = quads_.size();
    lent_ = lent_label_count_ > 0u || lent_quad_count_ > 0u;
}

void ModMenuView::draw(RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
                       u32 physical_height) {
    if (lent_) reclaim(frame);
    if (!matches_key(page, status, physical_width, physical_height)) {
        rebuild(page, status, physical_width, physical_height);
    }
    append_to(frame);
}

} // namespace engine::client
