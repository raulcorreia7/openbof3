#include "canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace bof3 {
namespace {

constexpr usize kWindowStyleCount = 5u;
constexpr u32 kMaxWindowStyle = 4u;
constexpr u32 kVioletWindowStyle = 4u;
constexpr u32 kBackdropStyleCount = 4u;
constexpr u32 kFrameSideCount = 4u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr f32 kByteMaxF = 255.0f;
constexpr f32 kMinBevelChannel = 0.01f;
constexpr f32 kUvInsetPx = 0.01f;
constexpr f32 kMinAspectRatio = 0.25f;
constexpr f32 kVirtualScreenHeightPx = 240.0f;
constexpr u32 kCornerSizePx = 16u;
constexpr u32 kEdgeSizePx = 8u;
constexpr f32 kCornerSizePxF = static_cast<f32>(kCornerSizePx);
constexpr f32 kEdgeSizePxF = static_cast<f32>(kEdgeSizePx);
constexpr f32 kEdgeMaxSpanPx = 7.98f;
constexpr f32 kEdgeMaxUvPx = 7.99f;
constexpr f32 kCornerMaxUvPx = 15.99f;
constexpr f32 kSwatchMaxSpanPx = 15.98f;
constexpr f32 kMinOrnateExtent = 0.08f;
constexpr f32 kFrameOverhangX = 3.0f;
constexpr f32 kFrameOverhangTopY = 4.0f;
constexpr f32 kFrameOverhangBottomY = 3.0f;
constexpr f32 kFrameInnerRightInset = 13.0f;
constexpr f32 kFrameInnerBottomInset = 15.0f;
constexpr f32 kFrameBottomEdgeInset = 7.0f;
constexpr f32 kFrameRightEdgeInset = 5.0f;
constexpr f32 kFrameRightEdgeOutset = 3.0f;
constexpr f32 kPlainDropOffsetPx = 3.0f;
constexpr f32 kWindowBorderPy = 0.0026f;
constexpr f32 kMinStripWidth = 0.02f;
constexpr f32 kBackdropEdgeInsetPx = 0.02f;
constexpr f32 kOrnateSwatchAlpha = 0.92f;
constexpr f32 kPlainSwatchAlpha = 0.72f;
constexpr Vec3 kOrnateVioletGain{1.15f, 1.05f, 1.85f};
constexpr Vec3 kOrnateDefaultGain{1.42f, 1.42f, 1.42f};
constexpr Vec3 kPlainVioletGain{0.95f, 0.88f, 1.40f};
constexpr f32 kBevelHiGain = 1.15f;
constexpr f32 kBevelLoGain = 1.10f;
constexpr f32 kBevelHiAlpha = 0.90f;
constexpr f32 kBevelLoAlpha = 0.88f;
constexpr f32 kOrnateWashAlpha = 0.48f;
constexpr f32 kPlainWashAlpha = 0.38f;
constexpr f32 kFallbackWashAlpha = 0.88f;
constexpr f32 kPanelEmphasizedAlpha = 0.72f;
constexpr f32 kPanelIdleAlpha = 0.56f;
constexpr f32 kPanelWashDim = 0.8f;
constexpr f32 kPanelEmphasizedBoost = 1.45f;
constexpr f32 kPanelIdleBoost = 1.05f;
constexpr f32 kPanelLoGain = 0.95f;
constexpr f32 kPanelBevelAlpha = 0.82f;
constexpr Vec4 kBackdropFallbackColor{0.10f, 0.09f, 0.08f, 0.96f};
constexpr Vec2 kInsetOriginUv{kUvInsetPx, kUvInsetPx};
constexpr Vec2 kCornerMaxUv{kCornerMaxUvPx, kCornerMaxUvPx};

Vec3 StyleBaseWash(u32 style) {
    static constexpr std::array<Vec3, kWindowStyleCount> kWashes{{
        {0.080f, 0.085f, 0.095f},
        {0.055f, 0.075f, 0.145f},
        {0.040f, 0.105f, 0.065f},
        {0.125f, 0.055f, 0.055f},
        {0.075f, 0.055f, 0.155f},
    }};
    return kWashes[std::min(style, kMaxWindowStyle)];
}

Vec3 StyleBevelColor(Span<const RenderImage> art, u32 style) {
    static constexpr std::array<Vec3, kWindowStyleCount> kFallback{{
        {41.0f / 255.0f, 41.0f / 255.0f, 41.0f / 255.0f},
        {32.0f / 255.0f, 32.0f / 255.0f, 41.0f / 255.0f},
        {24.0f / 255.0f, 49.0f / 255.0f, 24.0f / 255.0f},
        {41.0f / 255.0f, 32.0f / 255.0f, 24.0f / 255.0f},
        {32.0f / 255.0f, 32.0f / 255.0f, 49.0f / 255.0f},
    }};
    const auto slot = std::to_underlying(UIArt::StyleColors);
    if (art.size() > slot && art[slot].width > style && art[slot].height >= 1u &&
        art[slot].rgba.size() >= (usize{style} + 1u) * kRgbaBytesPerPixel) {
        const usize off = usize{style} * kRgbaBytesPerPixel;
        const f32 r = static_cast<f32>(std::to_integer<u8>(art[slot].rgba[off + 0u])) / kByteMaxF;
        const f32 g = static_cast<f32>(std::to_integer<u8>(art[slot].rgba[off + 1u])) / kByteMaxF;
        const f32 b = static_cast<f32>(std::to_integer<u8>(art[slot].rgba[off + 2u])) / kByteMaxF;
        if (std::max({r, g, b}) > kMinBevelChannel) return {r, g, b};
    }
    return kFallback[std::min(style, kMaxWindowStyle)];
}

// Retail Menu_DrawWindowFrame 9-slice gilded parchment outer surround.
bool DrawOrnateFrame(RenderFrameOutput& frame, Span<const RenderImage> art, f32 safe_ratio, f32 x, f32 y, f32 width,
                     f32 height, u32 layer) {
    const auto corners = std::to_underlying(UIArt::FrameCorners);
    const auto edges = std::to_underlying(UIArt::FrameEdges);
    if (width < kMinOrnateExtent || height < kMinOrnateExtent || art.size() < edges + kFrameSideCount) return false;
    for (u32 i = 0; i < kFrameSideCount; ++i) {
        if (art[corners + i].width < kCornerSizePx || art[corners + i].height < kCornerSizePx ||
            art[edges + i].width < kEdgeSizePx || art[edges + i].height < kEdgeSizePx)
            return false;
    }
    const f32 unit_y = 1.0f / kVirtualScreenHeightPx;
    const f32 unit_x = unit_y / safe_ratio;
    const f32 fx0 = x - kFrameOverhangX * unit_x;
    const f32 fy0 = y - kFrameOverhangTopY * unit_y;
    const f32 fx1 = x + width + kFrameOverhangX * unit_x;
    const f32 fy1 = y + height + kFrameOverhangBottomY * unit_y;
    const f32 inner_left = fx0 + kCornerSizePxF * unit_x;
    const f32 inner_right = fx1 - kFrameInnerRightInset * unit_x;
    const f32 inner_top = fy0 + kCornerSizePxF * unit_y;
    const f32 inner_bottom = fy1 - kFrameInnerBottomInset * unit_y;
    if (inner_right < inner_left || inner_bottom < inner_top) return false;

    constexpr Vec4 kTint{1.08f, 1.06f, 1.02f, 1.0f};
    const f32 edge_w = kEdgeSizePxF * unit_x;
    const f32 edge_h = kEdgeSizePxF * unit_y;
    const f32 corner_w = kCornerSizePxF * unit_x;
    const f32 corner_h = kCornerSizePxF * unit_y;
    const u32 top_tex = BindArt(frame, art[edges + 0u]);
    const u32 bot_tex = BindArt(frame, art[edges + 1u]);
    const u32 h_tiles = static_cast<u32>(std::ceil((inner_right - inner_left) / edge_w));
    for (u32 col = 0u; col < h_tiles; ++col) {
        const f32 cx = inner_left + static_cast<f32>(col) * edge_w;
        const f32 sw = std::min(edge_w, inner_right - cx);
        if (sw <= 0.0f) break;
        const Vec2 uv_end{kUvInsetPx + kEdgeMaxSpanPx * (sw / edge_w), kEdgeMaxUvPx};
        Quad(frame, top_tex, {cx, fy0}, {cx + sw, fy0 + edge_h}, kInsetOriginUv, uv_end, kTint, layer);
        Quad(frame, bot_tex, {cx, fy1 - kFrameBottomEdgeInset * unit_y}, {cx + sw, fy1 + unit_y}, kInsetOriginUv,
             uv_end, kTint, layer);
    }
    const u32 left_tex = BindArt(frame, art[edges + 2u]);
    const u32 right_tex = BindArt(frame, art[edges + 3u]);
    const u32 v_tiles = static_cast<u32>(std::ceil((inner_bottom - inner_top) / edge_h));
    for (u32 row = 0u; row < v_tiles; ++row) {
        const f32 cy = inner_top + static_cast<f32>(row) * edge_h;
        const f32 sh = std::min(edge_h, inner_bottom - cy);
        if (sh <= 0.0f) break;
        const Vec2 uv_end{kEdgeMaxUvPx, kUvInsetPx + kEdgeMaxSpanPx * (sh / edge_h)};
        Quad(frame, left_tex, {fx0, cy}, {fx0 + edge_w, cy + sh}, kInsetOriginUv, uv_end, kTint, layer);
        Quad(frame, right_tex, {fx1 - kFrameRightEdgeInset * unit_x, cy},
             {fx1 + kFrameRightEdgeOutset * unit_x, cy + sh}, kInsetOriginUv, uv_end, kTint, layer);
    }
    const u32 tl_tex = BindArt(frame, art[corners + 0u]);
    const u32 tr_tex = BindArt(frame, art[corners + 1u]);
    const u32 bl_tex = BindArt(frame, art[corners + 2u]);
    const u32 br_tex = BindArt(frame, art[corners + 3u]);
    Quad(frame, tl_tex, {fx0, fy0}, {fx0 + corner_w, fy0 + corner_h}, kInsetOriginUv, kCornerMaxUv, kTint, layer);
    Quad(frame, tr_tex, {inner_right, fy0}, {inner_right + corner_w, fy0 + corner_h}, kInsetOriginUv, kCornerMaxUv,
         kTint, layer);
    Quad(frame, bl_tex, {fx0, inner_bottom}, {fx0 + corner_w, inner_bottom + corner_h}, kInsetOriginUv, kCornerMaxUv,
         kTint, layer);
    Quad(frame, br_tex, {inner_right, inner_bottom}, {inner_right + corner_w, inner_bottom + corner_h}, kInsetOriginUv,
         kCornerMaxUv, kTint, layer);
    return true;
}

void DrawWindowSwatch(RenderFrameOutput& frame, const RenderImage& win, u32 style, f32 safe_ratio, f32 x, f32 y,
                      f32 width, f32 height, u32 layer, bool ornate) {
    const u32 active_style = (style + 1u) * kCornerSizePx <= win.width ? style : 0u;
    const f32 u0 = static_cast<f32>(active_style * kCornerSizePx);
    const u32 texture = BindArt(frame, win);
    const f32 tile_h = kCornerSizePxF / kVirtualScreenHeightPx;
    const f32 tile_w = tile_h / safe_ratio;
    const u32 rows = static_cast<u32>(std::ceil(height / tile_h));
    const u32 cols = static_cast<u32>(std::ceil(width / tile_w));
    const f32 swatch_alpha = ornate ? kOrnateSwatchAlpha : kPlainSwatchAlpha;
    Vec4 swatch_tint{1.0f, 1.0f, 1.0f, swatch_alpha};
    if (ornate) {
        const Vec3 gain = style == kVioletWindowStyle ? kOrnateVioletGain : kOrnateDefaultGain;
        swatch_tint = {gain.x, gain.y, gain.z, swatch_alpha};
    } else if (style == kVioletWindowStyle) {
        swatch_tint = {kPlainVioletGain.x, kPlainVioletGain.y, kPlainVioletGain.z, swatch_alpha};
    }
    for (u32 row = 0u; row < rows; ++row) {
        const f32 ty = static_cast<f32>(row) * tile_h;
        const f32 sh = std::min(tile_h, height - ty);
        if (sh <= 0.0f) break;
        const f32 dv = kSwatchMaxSpanPx * (sh / tile_h);
        for (u32 col = 0u; col < cols; ++col) {
            const f32 tx = static_cast<f32>(col) * tile_w;
            const f32 sw = std::min(tile_w, width - tx);
            if (sw <= 0.0f) break;
            const f32 du = kSwatchMaxSpanPx * (sw / tile_w);
            Quad(frame, texture, {x + tx, y + ty}, {x + tx + sw, y + ty + sh}, {u0 + kUvInsetPx, kUvInsetPx},
                 {u0 + kUvInsetPx + du, kUvInsetPx + dv}, swatch_tint, layer);
        }
    }
}

void DrawWindowBevel(RenderFrameOutput& frame, const Vec3& bevel, f32 px, f32 py, f32 x, f32 y, f32 width, f32 height,
                     u32 layer) {
    const Vec4 bevel_hi{bevel.r * kBevelHiGain, bevel.g * kBevelHiGain, bevel.b * kBevelHiGain, kBevelHiAlpha};
    const Vec4 bevel_lo{bevel.r * kBevelLoGain, bevel.g * kBevelLoGain, bevel.b * kBevelLoGain, kBevelLoAlpha};
    Rect(frame, x, y, width, py, bevel_hi, layer, BlendMode::Additive);
    Rect(frame, x, y + py, px, std::max(0.0f, height - py), bevel_hi, layer, BlendMode::Additive);
    Rect(frame, x, y + height - py, width, py, bevel_lo, layer, BlendMode::Subtractive);
    Rect(frame, x + width - px, y, px, std::max(0.0f, height - py), bevel_lo, layer, BlendMode::Subtractive);
}

void DrawPlainBorder(RenderFrameOutput& frame, f32 px, f32 py, f32 x, f32 y, f32 width, f32 height, u32 border) {
    const f32 right = x + width;
    const f32 bottom = y + height;
    constexpr Vec4 kInner{200.0f / 255.0f, 200.0f / 255.0f, 200.0f / 255.0f, 0.98f};
    constexpr Vec4 kOuter{140.0f / 255.0f, 140.0f / 255.0f, 140.0f / 255.0f, 0.95f};
    constexpr Vec4 kDrop{0.05f, 0.06f, 0.09f, 0.90f};
    Rect(frame, x, y - kPlainDropOffsetPx * py, width, py, kDrop, border);
    Rect(frame, x, bottom + 2.0f * py, width, py, kDrop, border);
    Rect(frame, x - kPlainDropOffsetPx * px, y, px, height, kDrop, border);
    Rect(frame, right + 2.0f * px, y, px, height, kDrop, border);
    Rect(frame, x - px, y - 2.0f * py, width + 2.0f * px, py, kOuter, border);
    Rect(frame, x - px, bottom + py, width + 2.0f * px, py, kOuter, border);
    Rect(frame, x - 2.0f * px, y - py, px, height + 2.0f * py, kOuter, border);
    Rect(frame, right + px, y - py, px, height + 2.0f * py, kOuter, border);
    Rect(frame, x - px, y - py, width + 2.0f * px, py, kInner, border);
    Rect(frame, x - px, bottom, width + 2.0f * px, py, kInner, border);
    Rect(frame, x - px, y, px, height, kInner, border);
    Rect(frame, right, y, px, height, kInner, border);
}

} // namespace

void DrawMenuBackdrop(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, u32 layer) {
    const u32 style = frame.window_style % kBackdropStyleCount;
    const usize slot = std::to_underlying(UIArt::MenuBackdrop) + style;
    if (slot >= art.size() || art[slot].width == 0u || art[slot].height == 0u) {
        Rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, kBackdropFallbackColor, layer);
        return;
    }
    const auto& strip = art[slot];
    const u32 texture = BindArt(frame, strip);
    const f32 safe_ratio = std::max(ratio, kMinAspectRatio);
    const f32 strip_w = static_cast<f32>(strip.width) / (static_cast<f32>(strip.height) * safe_ratio);
    const u32 cols = static_cast<u32>(std::ceil(1.0f / std::max(strip_w, kMinStripWidth)));
    const f32 max_u = static_cast<f32>(strip.width) - kBackdropEdgeInsetPx;
    const f32 max_v = static_cast<f32>(strip.height) - kBackdropEdgeInsetPx;
    constexpr Vec4 kTint{0.94f, 0.94f, 0.94f, 1.0f};
    for (u32 col = 0u; col < cols; ++col) {
        const f32 left = static_cast<f32>(col) * strip_w;
        const f32 span = std::min(strip_w, 1.0f - left);
        if (span <= 0.0f) break;
        const f32 du = max_u * (span / strip_w);
        Quad(frame, texture, {left, 0.0f}, {left + span, 1.0f}, kInsetOriginUv, {kUvInsetPx + du, kUvInsetPx + max_v},
             kTint, layer);
    }
}

void DrawWindowArt(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width,
                   f32 height, u32 layer, bool ornate) {
    if (width <= 0.0f || height <= 0.0f) return;
    const f32 safe_ratio = std::max(ratio, kMinAspectRatio);
    const u32 style = std::min<u32>(frame.window_style, kMaxWindowStyle);
    const Vec3 base = StyleBaseWash(style);
    const auto window_slot = std::to_underlying(UIArt::Window);
    const bool has_swatch =
        art.size() > window_slot && art[window_slot].width >= kCornerSizePx && art[window_slot].height >= kCornerSizePx;
    const f32 swatch_wash = ornate ? kOrnateWashAlpha : kPlainWashAlpha;
    const f32 wash_alpha = has_swatch ? swatch_wash : kFallbackWashAlpha;
    Quad(frame, 0u, {x, y}, {x + width, y + height}, {}, {}, {base.r, base.g, base.b, wash_alpha}, layer);
    if (has_swatch) DrawWindowSwatch(frame, art[window_slot], style, safe_ratio, x, y, width, height, layer, ornate);
    const f32 py = kWindowBorderPy;
    const f32 px = py / safe_ratio;
    DrawWindowBevel(frame, StyleBevelColor(art, style), px, py, x, y, width, height, layer);
    const u32 border = layer + 1u;
    if (!(ornate && DrawOrnateFrame(frame, art, safe_ratio, x, y, width, height, border))) {
        DrawPlainBorder(frame, px, py, x, y, width, height, border);
    }
}

void DrawPanelBox(RenderFrameOutput& frame, Span<const RenderImage> art, f32 ratio, f32 x, f32 y, f32 width, f32 height,
                  u32 layer, bool emphasized) {
    if (width <= 0.0f || height <= 0.0f) return;
    const f32 safe_ratio = std::max(ratio, kMinAspectRatio);
    const u32 style = std::min<u32>(frame.window_style, kMaxWindowStyle);
    const Vec3 base = StyleBaseWash(style);
    const f32 bg_alpha = emphasized ? kPanelEmphasizedAlpha : kPanelIdleAlpha;
    Quad(frame, 0u, {x, y}, {x + width, y + height}, {}, {},
         {base.r * kPanelWashDim, base.g * kPanelWashDim, base.b * kPanelWashDim, bg_alpha}, layer);
    const f32 py = 1.0f / kVirtualScreenHeightPx;
    const f32 px = py / safe_ratio;
    const Vec3 bevel = StyleBevelColor(art, style);
    const f32 boost = emphasized ? kPanelEmphasizedBoost : kPanelIdleBoost;
    const Vec4 hi{bevel.r * boost, bevel.g * boost, bevel.b * boost, kPanelBevelAlpha};
    const Vec4 lo{bevel.r * kPanelLoGain, bevel.g * kPanelLoGain, bevel.b * kPanelLoGain, kPanelBevelAlpha};
    const u32 border = layer + 1u;
    Rect(frame, x, y, width, py, hi, border, BlendMode::Additive);
    Rect(frame, x, y + py, px, std::max(0.0f, height - py), hi, border, BlendMode::Additive);
    Rect(frame, x, y + height - py, width, py, lo, border, BlendMode::Subtractive);
    Rect(frame, x + width - px, y, px, std::max(0.0f, height - py), lo, border, BlendMode::Subtractive);
}

} // namespace bof3
