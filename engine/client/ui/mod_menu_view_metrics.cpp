#include "mod_menu_view_internal.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace client::detail {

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

void PlaceHint(HintLayout& layout, const HintToken& token, f32 token_w, f32 max_width, f32 font_px, f32& cursor,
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

HintLayout WrapHints(f32 max_width, f32 font_px) noexcept {
    HintLayout layout;
    if (max_width <= 0.0f || font_px <= 0.0f) return layout;

    f32 cursor = 0.0f;
    usize line = 0u;
    bool line_empty = true;
    for (const HintToken& token : kHintTokens) {
        const f32 token_w = MeasureText(token.text, font_px);
        PlaceHint(layout, token, token_w, max_width, font_px, cursor, line, line_empty);
    }
    layout.line_count = layout.item_count == 0u ? 0u : line + 1u;
    return layout;
}

constexpr f32 kHintLineHeightRatio = 1.42f;
constexpr f32 kRequiredGapCount = 3.0f;
constexpr f32 kRequiredExtraPx = 8.0f;
constexpr f32 kRefWidthPx = 640.0f;
constexpr f32 kRefHeightPx = 720.0f;
constexpr f32 kMinScale = 0.45f;
constexpr f32 kMaxScale = 1.80f;
constexpr f32 kMinMarginPx = 4.0f;
constexpr f32 kMaxMarginRatio = 0.25f;
constexpr f32 kBasePadPx = 14.0f;
constexpr f32 kMinPadPx = 5.0f;
constexpr f32 kMaxPadPx = 28.0f;
constexpr f32 kMaxPadWidthRatio = 0.12f;
constexpr f32 kMaxPadHeightRatio = 0.08f;
constexpr f32 kBaseAccentHeightPx = 3.0f;
constexpr f32 kMaxAccentHeightRatio = 0.25f;
constexpr f32 kBaseGapPx = 8.0f;
constexpr f32 kMinGapPx = 3.0f;
constexpr f32 kMaxGapPx = 14.0f;
constexpr f32 kBaseRowPadPx = 8.0f;
constexpr f32 kMinRowPadPx = 4.0f;
constexpr f32 kMaxRowPadPx = 14.0f;
constexpr f32 kBaseTitlePx = 26.0f;
constexpr f32 kMinTitlePx = 10.0f;
constexpr f32 kMaxTitlePx = 42.0f;
constexpr f32 kHeaderHeightRatio = 1.65f;
constexpr f32 kBaseBadgePx = 15.0f;
constexpr f32 kMinBadgePx = 8.0f;
constexpr f32 kMaxBadgePx = 22.0f;
constexpr f32 kBaseStatusPx = 14.0f;
constexpr f32 kMinStatusPx = 8.0f;
constexpr f32 kMaxStatusPx = 22.0f;
constexpr f32 kBaseHintPx = 14.0f;
constexpr f32 kMinHintPx = 8.0f;
constexpr f32 kMaxHintPx = 20.0f;
constexpr f32 kFooterGapRatio = 0.75f;
constexpr f32 kStatusHeightRatio = 1.55f;
constexpr f32 kFloorHintPx = 7.0f;
constexpr f32 kFloorTitlePx = 9.0f;

f32 HintHeight(usize lines, f32 font_px) noexcept {
    return static_cast<f32>(lines) * font_px * kHintLineHeightRatio;
}

f32 RequiredHeight(const DrawerMetrics& m, f32 header_h, f32 hint_px, usize hint_lines) noexcept {
    return header_h + HintHeight(hint_lines, hint_px) + m.status_h + m.gap * kRequiredGapCount + kRequiredExtraPx;
}

} // namespace

bool InitMetrics(f32 width, f32 height, DrawerMetrics& m) noexcept {
    m.width = width;
    m.height = height;
    m.scale = std::clamp(std::min(width / kRefWidthPx, height / kRefHeightPx), kMinScale, kMaxScale);
    const f32 base_margin = std::round(std::min(width, height) * 0.022f);
    m.margin = std::min({std::max(kMinMarginPx, base_margin), width * kMaxMarginRatio, height * kMaxMarginRatio});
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

    m.pad = std::min({std::clamp(std::round(kBasePadPx * m.scale), kMinPadPx, kMaxPadPx), m.pw * kMaxPadWidthRatio,
                      m.ph * kMaxPadHeightRatio});
    m.cx0 = m.px + m.pad;
    m.cy0 = m.py + m.pad;
    m.cx1 = m.px + m.pw - m.pad;
    m.cy1 = m.py + m.ph - m.pad;
    m.cw = m.cx1 - m.cx0;
    m.ch = m.cy1 - m.cy0;
    if (m.cw <= 1.0f || m.ch <= 1.0f) return false;

    m.accent_h = std::min(std::max(2.0f, std::round(kBaseAccentHeightPx * m.scale)), m.ph * kMaxAccentHeightRatio);
    m.gap = std::clamp(std::round(kBaseGapPx * m.scale), kMinGapPx, kMaxGapPx);
    m.row_pad = std::clamp(std::round(kBaseRowPadPx * m.scale), kMinRowPadPx, kMaxRowPadPx);
    m.title_px = std::clamp(std::round(kBaseTitlePx * m.scale), kMinTitlePx, kMaxTitlePx);
    m.header_h = m.title_px * kHeaderHeightRatio;
    m.badge_px = std::clamp(std::round(kBaseBadgePx * m.scale), kMinBadgePx, kMaxBadgePx);
    m.status_px = std::clamp(std::round(kBaseStatusPx * m.scale), kMinStatusPx, kMaxStatusPx);
    m.hint_px = std::clamp(std::round(kBaseHintPx * m.scale), kMinHintPx, kMaxHintPx);
    m.footer_gap = m.gap * kFooterGapRatio;
    return true;
}

void FitMetrics(DrawerMetrics& m, bool has_status) noexcept {
    m.status_h = has_status ? m.status_px * kStatusHeightRatio : 0.0f;
    m.hints = WrapHints(m.cw, m.hint_px);
    while (m.hint_px > kFloorHintPx) {
        if (RequiredHeight(m, m.header_h, m.hint_px, m.hints.line_count) <= m.ch) break;
        m.hint_px -= 1.0f;
        m.hints = WrapHints(m.cw, m.hint_px);
    }
    while (m.title_px > kFloorTitlePx) {
        if (RequiredHeight(m, m.header_h, m.hint_px, m.hints.line_count) <= m.ch) break;
        m.title_px -= 1.0f;
        m.header_h = m.title_px * kHeaderHeightRatio;
    }
    m.hint_line_h = m.hint_px * kHintLineHeightRatio;
    m.footer_h = HintHeight(m.hints.line_count, m.hint_px);
}

} // namespace client::detail
