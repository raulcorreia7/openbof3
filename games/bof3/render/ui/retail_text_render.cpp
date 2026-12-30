#include <bof3/render/ui/retail_ui_presenter.hpp>

#include "ui_presenter_internal.hpp"

#include <algorithm>
#include <cmath>

namespace bof3::ui {
namespace {

using detail::MakeScreenSprite;
using detail::ToNorm;

constexpr f32 kHandBobAmplitudePx = 2.5f;
constexpr f32 kPageBobAmplitudePx = 2.0f;
constexpr u32 kHandBobPeriodTicks = 24u;
constexpr u32 kPageBobPeriodTicks = 18u;
constexpr f32 kTwoPi = 6.28318530718f;
constexpr f32 kColonTopShiftRatio = 0.25f;
constexpr f32 kMaxBrightInk = 1.25f;
constexpr u32 kBlankGlyphCell = kFontAtlasRows * kFontAtlasColumns;
constexpr u32 kLowerGCell = 55u;
constexpr f32 kLowerGDescenderShiftTexels = 1.5f;
constexpr f32 kDarkInkLumaThreshold = 0.35f;
constexpr f32 kDarkInkChannel = 0.75f;
constexpr f32 kBrightInkGain = 1.18f;
constexpr sdk::ColorRGBA kWhite{1.0f, 1.0f, 1.0f, 1.0f};

[[nodiscard]] ChromeRect ToPixelSnappedNorm(const ViewportCanvas& c, ChromeRect r, u32 viewport_w,
                                            u32 viewport_h) noexcept {
    const f32 vw = static_cast<f32>(viewport_w);
    const f32 vh = static_cast<f32>(viewport_h);
    const f32 x = std::round(c.X(r.x) * vw) / vw;
    const f32 y = std::round(c.Y(r.y) * vh) / vh;
    const f32 w = std::max(1.0f, std::round(c.W(r.w) * vw)) / vw;
    const f32 h = std::max(1.0f, std::round(c.H(r.h) * vh)) / vh;
    return {x, y, w, h};
}

[[nodiscard]] constexpr sdk::ColorRGBA ToSdkColor(core::Vec4 v) noexcept {
    return {v.x, v.y, v.z, v.w};
}

[[nodiscard]] f32 OscillatePx(u32 tick, u32 period, f32 amplitude) noexcept {
    if (period == 0u) return 0.0f;
    const f32 phase = static_cast<f32>(tick % period) / static_cast<f32>(period);
    return std::sin(phase * kTwoPi) * amplitude;
}

u32 EmitColonGlyph(UiDrawBatch& out, const ViewportCanvas& canvas, const BitmapFontMetrics& metrics, u64 latin_tex,
                   f32 inv_w, f32 inv_h, f32 scale, f32& pen_x, f32 ly, f32 height_px, bool dark, sdk::ColorRGBA ink,
                   u32 layer) {
    StrView dot = ".";
    const Opt<u32> dot_cell = NextRetailGlyphCell(dot);
    if (!dot_cell) {
        pen_x += static_cast<f32>(metrics.space_advance) * scale;
        return 0u;
    }
    const GlyphMetric& gm = metrics.glyphs[*dot_cell];
    const u32 col_x = (*dot_cell % kFontAtlasColumns) * kFontCellWidthPx + gm.left_bearing;
    const u32 row_y = (*dot_cell / kFontAtlasColumns) * kFontCellHeightPx + (dark ? kFontDarkRowOffsetPx : 0u);
    const f32 gw = static_cast<f32>(gm.width) * scale;
    const Vec2 uv0{static_cast<f32>(col_x) * inv_w, static_cast<f32>(row_y) * inv_h};
    const Vec2 uv1{static_cast<f32>(col_x + gm.width) * inv_w, static_cast<f32>(row_y + kFontCellHeightPx) * inv_h};
    out.PushSprite(MakeScreenSprite(latin_tex,
                                    ToNorm(canvas, {pen_x, ly - height_px * kColonTopShiftRatio, gw, height_px}), ink,
                                    layer, uv0, uv1, false));
    out.PushSprite(
        MakeScreenSprite(latin_tex, ToNorm(canvas, {pen_x, ly, gw, height_px}), ink, layer, uv0, uv1, false));
    pen_x += static_cast<f32>(gm.advance) * scale;
    return 2u;
}

} // namespace

u32 RetailUiPresenter::DrawText(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px,
                                StrView text, sdk::ColorRGBA color, u32 layer, u32 viewport_w, u32 viewport_h) const {
    if (text.empty() || height_px <= 0.0f) return 0u;
    const u64 latin_tex = TextureId(UIArt::Latin);
    const UVec2 latin_sz = TextureSize(UIArt::Latin);
    if (latin_tex == 0u || latin_sz.x == 0u || latin_sz.y == 0u || viewport_w == 0u || viewport_h == 0u) {
        out.PushLabel(canvas.X(lx), canvas.Y(ly), canvas.H(height_px), text, color, layer);
        return 0u;
    }

    const f32 inv_w = 1.0f / static_cast<f32>(latin_sz.x);
    const f32 inv_h = 1.0f / static_cast<f32>(latin_sz.y);
    const f32 scale = height_px / static_cast<f32>(kFontCellHeightPx);
    const bool dark = std::max({color.r, color.g, color.b}) < kDarkInkLumaThreshold;
    const sdk::ColorRGBA ink = dark ? sdk::ColorRGBA{kDarkInkChannel, kDarkInkChannel, kDarkInkChannel, color.a}
                                    : sdk::ColorRGBA{std::min(kMaxBrightInk, color.r * kBrightInkGain),
                                                     std::min(kMaxBrightInk, color.g * kBrightInkGain),
                                                     std::min(kMaxBrightInk, color.b * kBrightInkGain), color.a};

    f32 pen_x = lx;
    char prev_ch = '\0';
    u32 emitted = 0u;
    StrView cur = text;

    while (!cur.empty()) {
        const char ch = cur.front();
        const Opt<u32> cell = NextRetailGlyphCell(cur);
        if (!cell) {
            if (ch == ':') {
                emitted += EmitColonGlyph(out, canvas, m_font_metrics, latin_tex, inv_w, inv_h, scale, pen_x, ly,
                                          height_px, dark, ink, layer);
            } else {
                pen_x += static_cast<f32>(m_font_metrics.space_advance) * scale;
            }
            prev_ch = '\0';
            continue;
        }
        if (prev_ch != '\0') pen_x += BitmapFontMetrics::KerningPx(prev_ch, ch) * scale;
        if (*cell != kBlankGlyphCell) {
            const GlyphMetric& gm = m_font_metrics.glyphs[*cell];
            const u32 col_x = (*cell % kFontAtlasColumns) * kFontCellWidthPx + gm.left_bearing;
            const u32 row_y = (*cell / kFontAtlasColumns) * kFontCellHeightPx + (dark ? kFontDarkRowOffsetPx : 0u);
            const f32 gw = static_cast<f32>(gm.width) * scale;
            const f32 gy = ly + (*cell == kLowerGCell ? kLowerGDescenderShiftTexels * scale : 0.0f);
            const Vec2 uv0{static_cast<f32>(col_x) * inv_w, static_cast<f32>(row_y) * inv_h};
            const Vec2 uv1{static_cast<f32>(col_x + gm.width) * inv_w,
                           static_cast<f32>(row_y + kFontCellHeightPx) * inv_h};
            out.PushSprite(MakeScreenSprite(
                latin_tex, ToPixelSnappedNorm(canvas, {pen_x, gy, gw, height_px}, viewport_w, viewport_h), ink, layer,
                uv0, uv1, false));
            ++emitted;
            pen_x += static_cast<f32>(gm.advance) * scale;
        } else {
            pen_x += static_cast<f32>(m_font_metrics.space_advance) * scale;
        }
        prev_ch = ch;
    }
    return emitted;
}

void RetailUiPresenter::DrawHandCursor(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px,
                                       u32 tick, u32 layer) const {
    const u64 tex = TextureId(UIArt::Cursor);
    const UVec2 sz = TextureSize(UIArt::Cursor);
    if (tex == 0u || sz.x == 0u || sz.y == 0u || height_px <= 0.0f) return;
    const f32 bob_x = OscillatePx(tick, kHandBobPeriodTicks, kHandBobAmplitudePx);
    const f32 width_px = height_px * static_cast<f32>(sz.x) / static_cast<f32>(sz.y);
    out.PushSprite(MakeScreenSprite(tex, ToNorm(canvas, {lx + bob_x, ly, width_px, height_px}), kWhite, layer,
                                    {0.0f, 0.0f}, {1.0f, 1.0f}, false));
}

void RetailUiPresenter::DrawPageCursor(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 size_px,
                                       u32 tick, u32 layer) const {
    const u64 tex = TextureId(UIArt::Cursor);
    if (tex == 0u || size_px <= 0.0f) return;
    const f32 bob_y = OscillatePx(tick, kPageBobPeriodTicks, kPageBobAmplitudePx);
    out.PushSprite(MakeScreenSprite(tex, ToNorm(canvas, {lx, ly + bob_y, size_px, size_px}), kWhite, layer,
                                    {0.0f, 1.0f}, {1.0f, 0.0f}, false));
}

f32 RetailUiPresenter::MeasureButtonGlyphPx(sim::InputActionGlyph action, f32 height_px) const noexcept {
    constexpr f32 kGlyphTextRatio = 0.72f;
    constexpr f32 kBadgePadX = 5.0f;
    const sim::ButtonGlyphSpec spec = sim::ResolveButtonGlyph(m_glyph_family, action);
    const f32 text_px = std::max(5.0f, height_px * kGlyphTextRatio);
    const f32 text_w = MeasureProportionalTextPx(m_font_metrics, spec.text, text_px);
    return std::max(height_px + 2.0f, text_w + kBadgePadX);
}

f32 RetailUiPresenter::DrawButtonGlyph(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px,
                                       sim::InputActionGlyph action, u32 layer, u32 viewport_w, u32 viewport_h) const {
    if (height_px <= 0.0f) return 0.0f;
    constexpr f32 kGlyphTextRatio = 0.72f;
    constexpr f32 kBorderPx = 0.75f;
    const sim::ButtonGlyphSpec spec = sim::ResolveButtonGlyph(m_glyph_family, action);
    const f32 text_px = std::max(5.0f, height_px * kGlyphTextRatio);
    const f32 text_w = MeasureProportionalTextPx(m_font_metrics, spec.text, text_px);
    const f32 badge_w = MeasureButtonGlyphPx(action, height_px);
    const sdk::ColorRGBA border = ToSdkColor(spec.border_rgba);
    const sdk::ColorRGBA bg = ToSdkColor(spec.bg_rgba);
    const sdk::ColorRGBA fg = ToSdkColor(spec.fg_rgba);
    if (spec.shape == sim::GlyphBadgeShape::Keycap) {
        constexpr sdk::ColorRGBA kKeycapLip{0.06f, 0.08f, 0.12f, 0.95f};
        out.PushQuad(ToNorm(canvas, {lx, ly + 1.0f, badge_w, height_px}), kKeycapLip, layer);
    }
    out.PushQuad(ToNorm(canvas, {lx, ly, badge_w, height_px}), border, layer);
    out.PushQuad(ToNorm(canvas, {lx + kBorderPx, ly + kBorderPx, std::max(1.0f, badge_w - 2.0f * kBorderPx),
                                 std::max(1.0f, height_px - 2.0f * kBorderPx)}),
                 bg, layer + 1u);
    const f32 tx = lx + std::max(1.0f, (badge_w - text_w) * 0.5f);
    const f32 ty = ly + (height_px - text_px) * 0.5f;
    (void)DrawText(out, canvas, tx, ty, text_px, spec.text, fg, layer + 2u, viewport_w, viewport_h);
    return badge_w;
}

void RetailUiPresenter::DrawFooterHints(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas,
                                        Span<const FooterHint> hints, u32 layer, u32 viewport_w, u32 viewport_h) const {
    if (hints.empty()) return;
    constexpr ChromeRect kFooterRect{20.0f, 222.0f, 280.0f, 14.0f};
    constexpr f32 kHintFontPx = 7.0f;
    constexpr f32 kBadgeHeightPx = 9.0f;
    constexpr f32 kPadX = 6.0f;
    constexpr f32 kButtonLabelGapPx = 3.0f;
    constexpr f32 kGapPx = 8.0f;
    constexpr f32 kMinItemWidthPx = 8.0f;
    DrawWindow(out, skin, canvas, kFooterRect, layer);
    const SkinPalette pal = LookupSkinPalette(skin);
    f32 x = kFooterRect.x + kPadX;
    const f32 text_y = kFooterRect.y + (kFooterRect.h - kHintFontPx) * 0.5f;
    const f32 badge_y = kFooterRect.y + (kFooterRect.h - kBadgeHeightPx) * 0.5f;
    const f32 max_x = kFooterRect.x + kFooterRect.w - kPadX;
    for (const FooterHint& hint : hints) {
        if (x >= max_x) break;
        if (!hint.button.empty()) {
            if (const auto action = sim::ParsePromptGlyphToken(hint.button)) {
                const f32 bw = DrawButtonGlyph(out, canvas, x, badge_y, kBadgeHeightPx, *action, layer + 1u, viewport_w,
                                               viewport_h);
                x += bw + kButtonLabelGapPx;
            } else {
                (void)DrawText(out, canvas, x, text_y, kHintFontPx, hint.button, pal.accent, layer + 2u, viewport_w,
                               viewport_h);
                x += std::max(kMinItemWidthPx, MeasureProportionalTextPx(m_font_metrics, hint.button, kHintFontPx)) +
                     kButtonLabelGapPx;
            }
        }
        if (!hint.label.empty() && x < max_x) {
            (void)DrawText(out, canvas, x, text_y, kHintFontPx, hint.label, pal.text, layer + 2u, viewport_w,
                           viewport_h);
            x += std::max(kMinItemWidthPx, MeasureProportionalTextPx(m_font_metrics, hint.label, kHintFontPx)) + kGapPx;
        }
    }
}

} // namespace bof3::ui
