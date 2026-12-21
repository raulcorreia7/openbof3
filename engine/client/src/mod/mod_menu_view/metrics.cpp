#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace engine::client::detail {

namespace {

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

static_assert(std::size(kHintTokens) == kHintTokenCount);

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

f32 hint_height(usize lines, f32 font_px) noexcept {
    return static_cast<f32>(lines) * font_px * 1.42f;
}

f32 required_height(const DrawerMetrics& m, f32 header_h, f32 hint_px, usize hint_lines) noexcept {
    return header_h + hint_height(hint_lines, hint_px) + m.status_h + m.gap * 3.0f + 8.0f;
}

} // namespace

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

} // namespace engine::client::detail
