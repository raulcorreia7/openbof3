#include "menu/window_chrome.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3 {
namespace {

constexpr f32 kBorderPx = 1.0f;
constexpr f32 kOuterBorderPx = 2.0f;
constexpr f32 kOrnateCornerPx = 8.0f;
constexpr f32 kOrnateEdgePx = 4.0f;
constexpr f32 kShadowOffsetPx = 2.0f;
constexpr f32 kDropAlpha = 0.55f;
constexpr f32 kStripeAlpha = 0.08f;
constexpr f32 kTabPaddingPx = 4.0f;
constexpr f32 kTabFontPx = 8.0f;
constexpr usize kBackdropStripeCount = 6u;
constexpr f32 kBackdropTexAlpha = 0.94f;
constexpr openbof::ColorRGBA kGaugeFrameColor{0.78f, 0.78f, 0.72f, 0.92f};
constexpr openbof::ColorRGBA kGaugeBgColor{0.04f, 0.05f, 0.08f, 0.95f};
constexpr f32 kActiveTabTintScale = 0.45f;
constexpr f32 kActiveTabAlpha = 0.96f;

constexpr std::array<cstr, kWindowPaletteCount> kPaletteNames = {"Stone", "Blue", "Green", "Amber"};
constexpr std::array<cstr, kWindowBackdropCount> kBackdropNames = {"Tapestry 1", "Tapestry 2", "Tapestry 3",
                                                                   "Tapestry 4"};

constexpr std::array<SkinPalette, kWindowSkinCount> kSkinPalettes = {{
    // Classic 0..3: Stone, Blue, Green, Amber
    {{0.08f, 0.09f, 0.11f, 0.92f},
     {0.78f, 0.78f, 0.78f, 0.96f},
     {0.42f, 0.44f, 0.48f, 0.94f},
     {0.96f, 0.96f, 0.98f, 0.85f},
     {0.03f, 0.03f, 0.05f, 0.92f},
     {0.95f, 0.96f, 0.99f, 1.0f},
     {1.0f, 0.92f, 0.54f, 1.0f},
     {0.06f, 0.06f, 0.08f, 1.0f}},
    {{0.06f, 0.09f, 0.22f, 0.92f},
     {0.74f, 0.80f, 0.96f, 0.96f},
     {0.34f, 0.44f, 0.68f, 0.94f},
     {0.88f, 0.94f, 1.0f, 0.85f},
     {0.02f, 0.04f, 0.10f, 0.92f},
     {0.95f, 0.97f, 1.0f, 1.0f},
     {1.0f, 0.90f, 0.48f, 1.0f},
     {0.04f, 0.06f, 0.14f, 1.0f}},
    {{0.05f, 0.14f, 0.09f, 0.92f},
     {0.72f, 0.92f, 0.78f, 0.96f},
     {0.30f, 0.56f, 0.38f, 0.94f},
     {0.86f, 1.0f, 0.88f, 0.85f},
     {0.02f, 0.06f, 0.04f, 0.92f},
     {0.94f, 0.99f, 0.95f, 1.0f},
     {0.98f, 0.93f, 0.52f, 1.0f},
     {0.04f, 0.09f, 0.06f, 1.0f}},
    {{0.16f, 0.09f, 0.05f, 0.92f},
     {0.94f, 0.80f, 0.58f, 0.96f},
     {0.62f, 0.44f, 0.24f, 0.94f},
     {1.0f, 0.92f, 0.74f, 0.85f},
     {0.08f, 0.04f, 0.02f, 0.92f},
     {1.0f, 0.97f, 0.91f, 1.0f},
     {1.0f, 0.85f, 0.35f, 1.0f},
     {0.10f, 0.06f, 0.04f, 1.0f}},
    // Ornate 4..7: gilded parchment border variants over Stone, Blue, Green, Amber
    {{0.11f, 0.11f, 0.13f, 0.94f},
     {0.89f, 0.80f, 0.58f, 0.98f},
     {0.52f, 0.42f, 0.24f, 0.96f},
     {1.0f, 0.94f, 0.78f, 0.90f},
     {0.05f, 0.04f, 0.03f, 0.94f},
     {0.98f, 0.96f, 0.92f, 1.0f},
     {1.0f, 0.88f, 0.42f, 1.0f},
     {0.09f, 0.08f, 0.07f, 1.0f}},
    {{0.07f, 0.10f, 0.24f, 0.94f},
     {0.88f, 0.80f, 0.58f, 0.98f},
     {0.48f, 0.40f, 0.24f, 0.96f},
     {1.0f, 0.93f, 0.72f, 0.90f},
     {0.03f, 0.04f, 0.11f, 0.94f},
     {0.96f, 0.97f, 1.0f, 1.0f},
     {1.0f, 0.90f, 0.44f, 1.0f},
     {0.05f, 0.06f, 0.12f, 1.0f}},
    {{0.06f, 0.16f, 0.10f, 0.94f},
     {0.88f, 0.80f, 0.56f, 0.98f},
     {0.46f, 0.40f, 0.22f, 0.96f},
     {0.98f, 0.94f, 0.74f, 0.90f},
     {0.03f, 0.07f, 0.04f, 0.94f},
     {0.96f, 0.99f, 0.94f, 1.0f},
     {1.0f, 0.90f, 0.42f, 1.0f},
     {0.05f, 0.08f, 0.06f, 1.0f}},
    {{0.19f, 0.10f, 0.06f, 0.94f},
     {0.95f, 0.82f, 0.54f, 0.98f},
     {0.58f, 0.40f, 0.20f, 0.96f},
     {1.0f, 0.94f, 0.74f, 0.90f},
     {0.09f, 0.04f, 0.02f, 0.94f},
     {1.0f, 0.97f, 0.90f, 1.0f},
     {1.0f, 0.86f, 0.34f, 1.0f},
     {0.11f, 0.06f, 0.04f, 1.0f}},
}};

constexpr std::array<openbof::ColorRGBA, kWindowBackdropCount> kBackdropTints = {{
    {0.11f, 0.09f, 0.08f, 1.0f},
    {0.06f, 0.08f, 0.15f, 1.0f},
    {0.06f, 0.12f, 0.08f, 1.0f},
    {0.15f, 0.08f, 0.06f, 1.0f},
}};

[[nodiscard]] ChromeRect ToNorm(const ViewportCanvas& c, ChromeRect logical) noexcept {
    return {c.X(logical.x), c.Y(logical.y), c.W(logical.w), c.H(logical.h)};
}

void EmitUiSprite(ChromeDrawBuffer& out, u64 tex_id, ChromeRect rect, openbof::ColorRGBA tint, u32 layer) {
    out.PushSprite(openbof::SpriteDraw{{rect.x, rect.y, 0.0f},
                                       {rect.w, rect.h},
                                       {0.0f, 0.0f},
                                       {0.0f, 0.0f},
                                       {1.0f, 1.0f},
                                       tint,
                                       tex_id,
                                       0u,
                                       layer,
                                       openbof::kBlendAlpha,
                                       false,
                                       false,
                                       false,
                                       false,
                                       false});
}

void DrawNineSliceSprites(ChromeDrawBuffer& out, const ViewportCanvas& c, ChromeRect r, const NineSliceTextures& tex,
                          u32 layer) {
    const f32 cw = std::min(kOrnateCornerPx, r.w * 0.5f);
    const f32 ch = std::min(kOrnateCornerPx, r.h * 0.5f);
    const f32 iw = std::max(0.0f, r.w - 2.0f * cw);
    const f32 ih = std::max(0.0f, r.h - 2.0f * ch);
    constexpr openbof::ColorRGBA kWhite{1.0f, 1.0f, 1.0f, 1.0f};
    EmitUiSprite(out, tex.corner_tl, ToNorm(c, {r.x, r.y, cw, ch}), kWhite, layer + 1u);
    EmitUiSprite(out, tex.corner_tr, ToNorm(c, {r.x + cw + iw, r.y, cw, ch}), kWhite, layer + 1u);
    EmitUiSprite(out, tex.corner_bl, ToNorm(c, {r.x, r.y + ch + ih, cw, ch}), kWhite, layer + 1u);
    EmitUiSprite(out, tex.corner_br, ToNorm(c, {r.x + cw + iw, r.y + ch + ih, cw, ch}), kWhite, layer + 1u);
    if (iw > 0.0f) {
        EmitUiSprite(out, tex.edge_top, ToNorm(c, {r.x + cw, r.y, iw, ch}), kWhite, layer + 1u);
        EmitUiSprite(out, tex.edge_bottom, ToNorm(c, {r.x + cw, r.y + ch + ih, iw, ch}), kWhite, layer + 1u);
    }
    if (ih > 0.0f) {
        EmitUiSprite(out, tex.edge_left, ToNorm(c, {r.x, r.y + ch, cw, ih}), kWhite, layer + 1u);
        EmitUiSprite(out, tex.edge_right, ToNorm(c, {r.x + cw + iw, r.y + ch, cw, ih}), kWhite, layer + 1u);
    }
}

void DrawNineSliceQuads(ChromeDrawBuffer& out, const ViewportCanvas& c, ChromeRect r, const SkinPalette& pal,
                        bool ornate, u32 layer) {
    // Drop shadow
    out.PushQuad(ToNorm(c, {r.x + kShadowOffsetPx, r.y + kShadowOffsetPx, r.w, r.h}), {0.0f, 0.0f, 0.0f, kDropAlpha},
                 layer);
    // Outer frame (top, bottom, left, right)
    const f32 thick = ornate ? kOuterBorderPx : kBorderPx;
    out.PushQuad(ToNorm(c, {r.x - thick, r.y - thick, r.w + 2.0f * thick, thick}), pal.outer_edge, layer);
    out.PushQuad(ToNorm(c, {r.x - thick, r.y + r.h, r.w + 2.0f * thick, thick}), pal.outer_edge, layer);
    out.PushQuad(ToNorm(c, {r.x - thick, r.y, thick, r.h}), pal.outer_edge, layer);
    out.PushQuad(ToNorm(c, {r.x + r.w, r.y, thick, r.h}), pal.outer_edge, layer);
    // Interior fill
    out.PushQuad(ToNorm(c, r), pal.fill, layer);
    // Inner bevel edges
    out.PushQuad(ToNorm(c, {r.x, r.y, r.w, kBorderPx}), pal.highlight, layer + 1u);
    out.PushQuad(ToNorm(c, {r.x, r.y, kBorderPx, r.h}), pal.highlight, layer + 1u);
    out.PushQuad(ToNorm(c, {r.x, r.y + r.h - kBorderPx, r.w, kBorderPx}), pal.shadow, layer + 1u);
    out.PushQuad(ToNorm(c, {r.x + r.w - kBorderPx, r.y, kBorderPx, r.h}), pal.shadow, layer + 1u);
    if (ornate) {
        // 4 gilded corner finials
        const f32 cs = std::min(kOrnateEdgePx, std::min(r.w, r.h) * 0.25f);
        out.PushQuad(ToNorm(c, {r.x - kBorderPx, r.y - kBorderPx, cs, cs}), pal.inner_edge, layer + 1u);
        out.PushQuad(ToNorm(c, {r.x + r.w - cs + kBorderPx, r.y - kBorderPx, cs, cs}), pal.inner_edge, layer + 1u);
        out.PushQuad(ToNorm(c, {r.x - kBorderPx, r.y + r.h - cs + kBorderPx, cs, cs}), pal.inner_edge, layer + 1u);
        out.PushQuad(ToNorm(c, {r.x + r.w - cs + kBorderPx, r.y + r.h - cs + kBorderPx, cs, cs}), pal.inner_edge,
                     layer + 1u);
    }
}

} // namespace

void ChromeDrawBuffer::Clear() noexcept {
    quads.clear();
    labels.clear();
    sprites.clear();
    label_storage.clear();
}

void ChromeDrawBuffer::PushQuad(ChromeRect rect, openbof::ColorRGBA color, u32 layer) {
    if (rect.w <= 0.0f || rect.h <= 0.0f) return;
    quads.push_back({rect.x, rect.y, rect.w, rect.h, color, layer});
}

void ChromeDrawBuffer::PushLabel(f32 x, f32 y, f32 height, StrView text, openbof::ColorRGBA color, u32 layer) {
    if (text.empty() || height <= 0.0f) return;
    label_storage.emplace_back(text);
    const cstr ptr = label_storage.back().c_str();
    labels.push_back({x, y, height, ptr, color, layer});
    // Refresh pointers in case vector reallocated.
    for (usize i = 0u; i < labels.size(); ++i) {
        labels[i].text = label_storage[i].c_str();
    }
}

void ChromeDrawBuffer::PushSprite(const openbof::SpriteDraw& sprite) {
    sprites.push_back(sprite);
}

WindowSkin SkinFromIndex(u8 skin_index, u8 backdrop) noexcept {
    const u8 wrapped = static_cast<u8>(skin_index % kWindowSkinCount);
    const u8 palette = static_cast<u8>(wrapped % kWindowPaletteCount);
    const WindowFrameMode mode = wrapped >= kWindowPaletteCount ? WindowFrameMode::Ornate : WindowFrameMode::Classic;
    return {palette, mode, static_cast<u8>(backdrop % kWindowBackdropCount)};
}

SkinPalette LookupSkinPalette(WindowSkin skin) noexcept {
    return kSkinPalettes[skin.Index()];
}

cstr WindowPaletteName(u8 palette) noexcept {
    return kPaletteNames[palette % kWindowPaletteCount];
}

cstr WindowFrameModeName(WindowFrameMode mode) noexcept {
    return mode == WindowFrameMode::Ornate ? "Ornate" : "Classic";
}

cstr WindowBackdropName(u8 backdrop) noexcept {
    return kBackdropNames[backdrop % kWindowBackdropCount];
}

void DrawChromeBackdrop(ChromeDrawBuffer& out, WindowSkin skin, f32 ratio, u32 layer, u64 backdrop_tex) {
    (void)ratio;
    const openbof::ColorRGBA base = kBackdropTints[skin.backdrop % kWindowBackdropCount];
    out.clear_color = base;
    out.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, base, layer);
    if (backdrop_tex != 0u) {
        EmitUiSprite(out, backdrop_tex, {0.0f, 0.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, kBackdropTexAlpha}, layer);
        return;
    }
    const f32 stripe_w = 1.0f / static_cast<f32>(kBackdropStripeCount);
    const openbof::ColorRGBA weave{std::min(1.0f, base.r + kStripeAlpha), std::min(1.0f, base.g + kStripeAlpha),
                                   std::min(1.0f, base.b + kStripeAlpha), 1.0f};
    for (usize i = 0u; i < kBackdropStripeCount; i += 2u) {
        out.PushQuad({static_cast<f32>(i) * stripe_w, 0.0f, stripe_w * 0.5f, 1.0f}, weave, layer);
    }
}

void DrawChromeWindow(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect logical_rect,
                      u32 layer, const NineSliceTextures* textures) {
    if (logical_rect.w <= 0.0f || logical_rect.h <= 0.0f) return;
    const SkinPalette pal = LookupSkinPalette(skin);
    const bool ornate = (skin.mode == WindowFrameMode::Ornate);
    if (textures != nullptr && textures->HasAllSlices()) {
        out.PushQuad(ToNorm(canvas, logical_rect), pal.fill, layer);
        DrawNineSliceSprites(out, canvas, logical_rect, *textures, layer);
        return;
    }
    DrawNineSliceQuads(out, canvas, logical_rect, pal, ornate, layer);
}

void DrawChromeGauge(ChromeDrawBuffer& out, const ViewportCanvas& canvas, ChromeRect logical_rect, f32 fill_ratio,
                     openbof::ColorRGBA fill_color, u32 layer) {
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

void DrawChromeCursor(ChromeDrawBuffer& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 size_px,
                      openbof::ColorRGBA color, u32 layer) {
    DrawChromeText(out, canvas, lx, ly, size_px, ">", color, layer);
}

void DrawChromeText(ChromeDrawBuffer& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px, StrView text,
                    openbof::ColorRGBA color, u32 layer) {
    out.PushLabel(canvas.X(lx), canvas.Y(ly), canvas.H(height_px), text, color, layer);
}

void DrawChromeTabs(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect logical_rect,
                    Span<const StrView> titles, usize active_index, u32 layer) {
    if (titles.empty()) return;
    const SkinPalette pal = LookupSkinPalette(skin);
    const f32 tab_w = logical_rect.w / static_cast<f32>(titles.size());
    for (usize i = 0u; i < titles.size(); ++i) {
        const bool active = (i == active_index);
        const ChromeRect cell{logical_rect.x + static_cast<f32>(i) * tab_w, logical_rect.y, tab_w - 1.0f,
                              logical_rect.h};
        const openbof::ColorRGBA bg =
            active ? openbof::ColorRGBA{pal.inner_edge.r * kActiveTabTintScale, pal.inner_edge.g * kActiveTabTintScale,
                                        pal.inner_edge.b * kActiveTabTintScale, kActiveTabAlpha}
                   : pal.shadow;
        out.PushQuad(ToNorm(canvas, cell), bg, layer);
        DrawChromeText(out, canvas, cell.x + kTabPaddingPx, cell.y + (cell.h - kTabFontPx) * 0.5f, kTabFontPx,
                       titles[i], active ? pal.accent : pal.text, layer + 1u);
    }
}

} // namespace bof3
