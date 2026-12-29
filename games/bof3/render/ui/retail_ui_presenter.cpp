#include <bof3/render/ui/retail_ui_presenter.hpp>

#include "ui_presenter_internal.hpp"

#include <algorithm>
#include <cmath>

namespace bof3::ui {
namespace {

using detail::MakeScreenSprite;
using detail::ToNorm;

// Frame-scoped single-authority native UI gate matching UiScreenBit bits 0..11.
struct NativeUiScreenGateState {
    u32 replaced_screens_mask = 0u;
    u32 active_screen_bit = 0u;
    bool vanilla = false;
};

thread_local NativeUiScreenGateState g_native_ui_screen_gate{};

[[nodiscard]] inline bool ActiveScreenSuppressed() noexcept {
    const u32 bit = g_native_ui_screen_gate.active_screen_bit;
    if (bit == 0u || g_native_ui_screen_gate.vanilla) return false;
    return (g_native_ui_screen_gate.replaced_screens_mask & bit) != 0u;
}

constexpr f32 kCornerPx = 16.0f;
constexpr f32 kEdgePx = 8.0f;
constexpr f32 kSwatchPx = 16.0f;
constexpr f32 kFrameOverhangX = 3.0f;
constexpr f32 kFrameOverhangTopY = 4.0f;
constexpr f32 kFrameOverhangBottomY = 3.0f;
constexpr f32 kBackdropStripPx = 64.0f;
constexpr f32 kSwatchAlpha = 0.94f;
constexpr f32 kBackdropAlpha = 1.0f;
constexpr f32 kUvInsetPx = 0.05f;
constexpr f32 kTabFontPx = 7.5f;
constexpr f32 kTabInsetX = 6.0f;
constexpr f32 kHeaderPromptFontPx = 10.0f;
constexpr f32 kEyeBandYRatio = 0.34f;
constexpr f32 kEyeBandHeightRatio = 0.09f;
constexpr f32 kEyeBandLeftRatio = 0.22f;
constexpr f32 kEyeBandWidthRatio = 0.56f;
constexpr f32 kMouthBandYRatio = 0.66f;
constexpr f32 kMouthBandLeftRatio = 0.36f;
constexpr f32 kMouthBandWidthRatio = 0.28f;
constexpr f32 kMouthMaxHeightRatio = 0.11f;
constexpr sdk::ColorRGBA kFrameTint{1.06f, 1.04f, 1.00f, 1.0f};
constexpr sdk::ColorRGBA kGaugeFrameColor{0.78f, 0.78f, 0.72f, 0.92f};
constexpr sdk::ColorRGBA kGaugeBgColor{0.04f, 0.05f, 0.08f, 0.95f};
constexpr sdk::ColorRGBA kEyelidColor{0.18f, 0.12f, 0.10f, 0.72f};
constexpr sdk::ColorRGBA kMouthColor{0.22f, 0.08f, 0.08f, 0.78f};

void DrawClassicWindowFrame(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect r,
                            u32 border_layer) {
    constexpr f32 kLinePx = 1.0f;
    const SkinPalette pal = LookupSkinPalette(skin);
    out.PushQuad(ToNorm(canvas, {r.x - kLinePx, r.y - kLinePx, r.w + 2.0f * kLinePx, kLinePx}), pal.shadow,
                 border_layer);
    out.PushQuad(ToNorm(canvas, {r.x - kLinePx, r.y + r.h, r.w + 2.0f * kLinePx, kLinePx}), pal.shadow, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x - kLinePx, r.y, kLinePx, r.h}), pal.shadow, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x + r.w, r.y, kLinePx, r.h}), pal.shadow, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x, r.y, r.w, kLinePx}), pal.highlight, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x, r.y, kLinePx, r.h}), pal.highlight, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x, r.y + r.h - kLinePx, r.w, kLinePx}), pal.inner_edge, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x + r.w - kLinePx, r.y, kLinePx, r.h}), pal.inner_edge, border_layer);
}

void DrawNineSliceInterior(UiDrawBatch& out, const ViewportCanvas& canvas, WindowSkin skin, ChromeRect logical_rect,
                           u64 window_swatch, UVec2 win_sz, u32 layer) {
    if (window_swatch == 0u || win_sz.x < static_cast<u32>(kSwatchPx) || win_sz.y < static_cast<u32>(kSwatchPx)) return;
    const f32 inv_w = 1.0f / static_cast<f32>(win_sz.x);
    const f32 inv_h = 1.0f / static_cast<f32>(win_sz.y);
    const u32 style = skin.palette % kWindowPaletteCount;
    const f32 u0_px = static_cast<f32>(style) * kSwatchPx + kUvInsetPx;
    const f32 u_span_px = kSwatchPx - 2.0f * kUvInsetPx;
    const f32 v_span_px = kSwatchPx - 2.0f * kUvInsetPx;
    const f32 u0 = u0_px * inv_w;
    const f32 u1 = (u0_px + u_span_px) * inv_w;
    const f32 v0 = kUvInsetPx * inv_h;
    const f32 v1 = (kUvInsetPx + v_span_px) * inv_h;
    out.PushSprite(MakeScreenSprite(window_swatch, ToNorm(canvas, logical_rect), {1.0f, 1.0f, 1.0f, kSwatchAlpha},
                                    layer, {u0, v0}, {u1, v1}, false));
}

} // namespace

void SetNativeUiReplacedScreens(u32 replaced_screens_mask, bool vanilla) noexcept {
    g_native_ui_screen_gate.replaced_screens_mask = replaced_screens_mask;
    g_native_ui_screen_gate.vanilla = vanilla;
}

void SetNativeUiActiveScreenBit(u32 screen_bit) noexcept {
    g_native_ui_screen_gate.active_screen_bit = screen_bit;
}

u32 NativeUiReplacedScreensMask() noexcept {
    return g_native_ui_screen_gate.replaced_screens_mask;
}

bool NativeUiVanillaMode() noexcept {
    return g_native_ui_screen_gate.vanilla;
}

bool ShouldRenderNativeUiScreen(u32 replaced_screens_mask, u32 screen_bit, bool vanilla) noexcept {
    return vanilla || ((replaced_screens_mask & screen_bit) == 0u);
}

bool ShouldRenderNativeUiScreen(u32 screen_bit) noexcept {
    return ShouldRenderNativeUiScreen(g_native_ui_screen_gate.replaced_screens_mask, screen_bit,
                                      g_native_ui_screen_gate.vanilla);
}

void RetailUiPresenter::DrawBackdrop(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, u32 layer) const {
    if (ActiveScreenSuppressed()) return;
    const SkinPalette pal = LookupSkinPalette(skin);
    out.SetClearColor(pal.backdrop);
    const u64 tex = TextureId(UIArt::MenuBackdrop, skin.backdrop % kWindowBackdropCount);
    if (tex == 0u) return;

    const UVec2 sz = TextureSize(UIArt::MenuBackdrop, skin.backdrop % kWindowBackdropCount);
    const f32 strip_w = sz.x > 0u ? static_cast<f32>(sz.x) : kBackdropStripPx;
    const f32 min_x = canvas.VisibleMinX();
    const f32 max_x = canvas.VisibleMaxX();
    const i32 start_idx = ::core::math::FloorI32(min_x / strip_w);
    const i32 end_idx = static_cast<i32>(std::ceil(max_x / strip_w));
    for (i32 idx = start_idx; idx < end_idx; ++idx) {
        const f32 tile_x = static_cast<f32>(idx) * strip_w;
        const f32 x0 = std::max(tile_x, min_x);
        const f32 x1 = std::min(tile_x + strip_w, max_x);
        const f32 w = x1 - x0;
        if (w <= 0.0f) continue;
        const f32 u0 = (x0 - tile_x) / strip_w;
        const f32 u1 = (x1 - tile_x) / strip_w;
        out.PushSprite(MakeScreenSprite(tex, ToNorm(canvas, {x0, 0.0f, w, kVirtualCanvasHeightPx}),
                                        {1.0f, 1.0f, 1.0f, kBackdropAlpha}, layer, {u0, 0.0f}, {u1, 1.0f}, false));
    }
}

void RetailUiPresenter::DrawWindow(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas,
                                   ChromeRect logical_rect, u32 layer) const {
    if (ActiveScreenSuppressed()) return;
    if (logical_rect.w <= 0.0f || logical_rect.h <= 0.0f) return;
    const NineSliceTextures tex = NineSlice(skin);
    DrawNineSliceInterior(out, canvas, skin, logical_rect, tex.window_swatch, TextureSize(UIArt::Window), layer);

    if (skin.mode == WindowFrameMode::Classic) {
        DrawClassicWindowFrame(out, skin, canvas, logical_rect, layer + 1u);
        return;
    }
    if (!tex.HasAllSlices()) return;

    const f32 fx0 = logical_rect.x - kFrameOverhangX;
    const f32 fy0 = logical_rect.y - kFrameOverhangTopY;
    const f32 fx1 = logical_rect.x + logical_rect.w + kFrameOverhangX;
    const f32 fy1 = logical_rect.y + logical_rect.h + kFrameOverhangBottomY;
    const f32 corner = std::min({kCornerPx, (fx1 - fx0) * 0.5f, (fy1 - fy0) * 0.5f});
    const u32 border = layer + 1u;
    const f32 e_uv0 = kUvInsetPx / kEdgePx;
    const f32 e_uv1 = (kEdgePx - kUvInsetPx) / kEdgePx;
    const f32 c_uv0 = kUvInsetPx / kCornerPx;
    const f32 c_uv1 = (kCornerPx - kUvInsetPx) / kCornerPx;

    const f32 h_start = fx0 + corner;
    const f32 h_span = (fx1 - corner) - h_start;
    if (h_span > 0.0f) {
        out.PushSprite(MakeScreenSprite(tex.edge_top, ToNorm(canvas, {h_start, fy0, h_span, kEdgePx}), kFrameTint,
                                        border, {e_uv0, e_uv0}, {e_uv1, e_uv1}, false));
        out.PushSprite(MakeScreenSprite(tex.edge_bottom, ToNorm(canvas, {h_start, fy1 - kEdgePx, h_span, kEdgePx}),
                                        kFrameTint, border, {e_uv0, e_uv0}, {e_uv1, e_uv1}, false));
    }

    const f32 v_start = fy0 + corner;
    const f32 v_span = (fy1 - corner) - v_start;
    if (v_span > 0.0f) {
        out.PushSprite(MakeScreenSprite(tex.edge_left, ToNorm(canvas, {fx0, v_start, kEdgePx, v_span}), kFrameTint,
                                        border, {e_uv0, e_uv0}, {e_uv1, e_uv1}, false));
        out.PushSprite(MakeScreenSprite(tex.edge_right, ToNorm(canvas, {fx1 - kEdgePx, v_start, kEdgePx, v_span}),
                                        kFrameTint, border, {e_uv0, e_uv0}, {e_uv1, e_uv1}, false));
    }

    out.PushSprite(MakeScreenSprite(tex.corner_tl, ToNorm(canvas, {fx0, fy0, corner, corner}), kFrameTint, border,
                                    {c_uv0, c_uv0}, {c_uv1, c_uv1}, false));
    out.PushSprite(MakeScreenSprite(tex.corner_tr, ToNorm(canvas, {fx1 - corner, fy0, corner, corner}), kFrameTint,
                                    border, {c_uv0, c_uv0}, {c_uv1, c_uv1}, false));
    out.PushSprite(MakeScreenSprite(tex.corner_bl, ToNorm(canvas, {fx0, fy1 - corner, corner, corner}), kFrameTint,
                                    border, {c_uv0, c_uv0}, {c_uv1, c_uv1}, false));
    out.PushSprite(MakeScreenSprite(tex.corner_br, ToNorm(canvas, {fx1 - corner, fy1 - corner, corner, corner}),
                                    kFrameTint, border, {c_uv0, c_uv0}, {c_uv1, c_uv1}, false));
}

void RetailUiPresenter::DrawHeaderBar(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, StrView prompt,
                                      u32 layer, u32 viewport_w, u32 viewport_h) const {
    if (ActiveScreenSuppressed()) return;
    DrawWindow(out, skin, canvas, {kRetailMenuHeaderX, kRetailMenuHeaderY, kRetailMenuHeaderW, kRetailMenuHeaderH},
               layer);
    if (!prompt.empty()) {
        const SkinPalette pal = LookupSkinPalette(skin);
        DrawText(out, canvas, kRetailMenuPromptX, kRetailMenuPromptY, kHeaderPromptFontPx, prompt, pal.text, layer + 2u,
                 viewport_w, viewport_h);
    }
}

bool RetailUiPresenter::DrawPortrait(UiDrawBatch& out, const ViewportCanvas& canvas,
                                     const PortraitExpressionState& expr, f32 lx, f32 ly, f32 height_px, u32 tick,
                                     u32 layer) const {
    if (ActiveScreenSuppressed()) return false;
    if (height_px <= 0.0f) return false;
    const u64 tex = PortraitTextureId(expr.actor);
    const usize actor_idx = std::min<usize>(static_cast<usize>(expr.actor), kPortraitActorCount - 1u);
    const UVec2 sz = TextureSize(UIArt::Portraits, actor_idx);
    if (tex == 0u || sz.x == 0u || sz.y == 0u) return false;

    const PortraitDrawSpec spec = BuildPortraitDrawSpec(expr, tick);
    const f32 width_px = height_px * static_cast<f32>(sz.x) / static_cast<f32>(sz.y);
    const f32 px = lx + spec.shake_x_px;
    const f32 py = ly + spec.bounce_y_px;
    const sdk::ColorRGBA tint{spec.tint.x, spec.tint.y, spec.tint.z, spec.tint.w};
    out.PushSprite(MakeScreenSprite(tex, ToNorm(canvas, {px, py, width_px, height_px}), tint, layer, {0.0f, 0.0f},
                                    {1.0f, 1.0f}, spec.flip_horizontal));

    if (spec.eye_close_ratio > 0.0f) {
        const f32 ex = px + width_px * kEyeBandLeftRatio;
        const f32 ey = py + height_px * kEyeBandYRatio;
        const f32 ew = width_px * kEyeBandWidthRatio;
        const f32 eh = height_px * kEyeBandHeightRatio * spec.eye_close_ratio;
        out.PushQuad(ToNorm(canvas, {ex, ey, ew, eh}), kEyelidColor, layer + 1u);
    }
    if (spec.mouth_open_ratio > 0.0f) {
        const f32 mx = px + width_px * kMouthBandLeftRatio;
        const f32 my = py + height_px * kMouthBandYRatio;
        const f32 mw = width_px * kMouthBandWidthRatio;
        const f32 mh = height_px * kMouthMaxHeightRatio * spec.mouth_open_ratio;
        out.PushQuad(ToNorm(canvas, {mx, my, mw, mh}), kMouthColor, layer + 1u);
    }
    return true;
}

void RetailUiPresenter::DrawGauge(UiDrawBatch& out, const ViewportCanvas& canvas, ChromeRect logical_rect,
                                  f32 fill_ratio, sdk::ColorRGBA fill_color, u32 layer) {
    if (logical_rect.w <= 0.0f || logical_rect.h <= 0.0f) return;
    const f32 clamped = std::clamp(fill_ratio, 0.0f, 1.0f);
    out.PushQuad(
        ToNorm(canvas, {logical_rect.x - 0.5f, logical_rect.y - 0.5f, logical_rect.w + 1.0f, logical_rect.h + 1.0f}),
        kGaugeFrameColor, layer);
    out.PushQuad(ToNorm(canvas, logical_rect), kGaugeBgColor, layer);
    if (clamped > 0.0f) {
        out.PushQuad(ToNorm(canvas, {logical_rect.x, logical_rect.y, logical_rect.w * clamped, logical_rect.h}),
                     fill_color, layer + 1u);
    }
}

void RetailUiPresenter::DrawTabs(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas,
                                 ChromeRect logical_rect, Span<const StrView> titles, usize active_index, u32 layer,
                                 u32 viewport_w, u32 viewport_h) const {
    if (ActiveScreenSuppressed()) return;
    if (titles.empty()) return;
    DrawWindow(out, skin, canvas, logical_rect, layer);
    const SkinPalette pal = LookupSkinPalette(skin);
    const f32 usable_w = std::max(0.0f, logical_rect.w - 2.0f * kTabInsetX);
    const f32 tab_w = usable_w / static_cast<f32>(titles.size());
    constexpr f32 kTabUnderlineH = 1.5f;
    constexpr f32 kTabUnderlinePadX = 2.0f;
    constexpr f32 kTabUnderlineOffsetY = 2.5f;
    for (usize i = 0u; i < titles.size(); ++i) {
        const bool active = (i == active_index);
        const f32 slot_x = logical_rect.x + kTabInsetX + static_cast<f32>(i) * tab_w;
        const f32 text_w = MeasureProportionalTextPx(m_font_metrics, titles[i], kTabFontPx);
        const f32 tx = slot_x + std::max(0.0f, (tab_w - text_w) * 0.5f);
        const f32 ty = logical_rect.y + (logical_rect.h - kTabFontPx) * 0.5f;
        if (active) {
            const f32 uw = std::max(4.0f, tab_w - 2.0f * kTabUnderlinePadX);
            out.PushQuad(ToNorm(canvas, {slot_x + kTabUnderlinePadX,
                                         logical_rect.y + logical_rect.h - kTabUnderlineOffsetY, uw, kTabUnderlineH}),
                         pal.accent, layer + 1u);
        }
        DrawText(out, canvas, tx, ty, kTabFontPx, titles[i], active ? pal.accent : pal.text, layer + 2u, viewport_w,
                 viewport_h);
    }
}

} // namespace bof3::ui
