#include <bof3/render/ui/window_chrome.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3::ui {
namespace {

constexpr f32 kCornerPx = 16.0f;
constexpr f32 kEdgePx = 8.0f;
constexpr f32 kSwatchPx = 16.0f;
constexpr f32 kFrameOverhangX = 3.0f;
constexpr f32 kFrameOverhangTopY = 4.0f;
constexpr f32 kFrameOverhangBottomY = 3.0f;
constexpr f32 kTabPaddingPx = 4.0f;
constexpr f32 kTabFontPx = 8.0f;
constexpr f32 kBackdropTexAlpha = 0.94f;
constexpr f32 kSwatchAlpha = 0.90f;
constexpr f32 kHandAspect = 2.0f; // retail cursor sprite is 24x12
constexpr f32 kHandBobAmplitudePx = 2.5f;
constexpr f32 kPageBobAmplitudePx = 2.0f;
constexpr u32 kHandBobPeriodTicks = 24u;
constexpr u32 kPageBobPeriodTicks = 18u;
constexpr f32 kTwoPi = 6.28318530718f;
constexpr f32 kUvInset = 0.01f;
constexpr openbof::ColorRGBA kWhite{1.0f, 1.0f, 1.0f, 1.0f};
constexpr openbof::ColorRGBA kGaugeFrameColor{0.78f, 0.78f, 0.72f, 0.92f};
constexpr openbof::ColorRGBA kGaugeBgColor{0.04f, 0.05f, 0.08f, 0.95f};
constexpr f32 kActiveTabTintScale = 0.45f;
constexpr f32 kActiveTabAlpha = 0.96f;
constexpr f32 kDefaultFillAlpha = 0.86f;
constexpr usize kSliceSlotBr = 3u;
constexpr usize kSliceSideCount = 4u;
constexpr f32 kSwatchSliceUWidth = 0.20f;

constexpr std::array<cstr, kWindowPaletteCount> kPaletteNames = {"Stone", "Blue", "Green", "Amber"};
constexpr std::array<cstr, kWindowBackdropCount> kBackdropNames = {"Tapestry 1", "Tapestry 2", "Tapestry 3",
                                                                   "Tapestry 4"};

constexpr std::array<SkinPalette, kWindowSkinCount> kSkinPalettes = {{
    // Classic 0..3: Stone, Blue, Green, Amber
    {{0.08f, 0.09f, 0.11f, kDefaultFillAlpha},
     {0.78f, 0.78f, 0.78f, 0.96f},
     {0.42f, 0.44f, 0.48f, 0.94f},
     {0.96f, 0.96f, 0.98f, 0.85f},
     {0.03f, 0.03f, 0.05f, 0.92f},
     {0.95f, 0.96f, 0.99f, 1.0f},
     {1.0f, 0.92f, 0.54f, 1.0f},
     {0.06f, 0.06f, 0.08f, 1.0f}},
    {{0.06f, 0.09f, 0.22f, kDefaultFillAlpha},
     {0.74f, 0.80f, 0.96f, 0.96f},
     {0.34f, 0.44f, 0.68f, 0.94f},
     {0.88f, 0.94f, 1.0f, 0.85f},
     {0.02f, 0.04f, 0.10f, 0.92f},
     {0.95f, 0.97f, 1.0f, 1.0f},
     {1.0f, 0.90f, 0.48f, 1.0f},
     {0.04f, 0.06f, 0.14f, 1.0f}},
    {{0.05f, 0.14f, 0.09f, kDefaultFillAlpha},
     {0.72f, 0.92f, 0.78f, 0.96f},
     {0.30f, 0.56f, 0.38f, 0.94f},
     {0.86f, 1.0f, 0.88f, 0.85f},
     {0.02f, 0.06f, 0.04f, 0.92f},
     {0.94f, 0.99f, 0.95f, 1.0f},
     {0.98f, 0.93f, 0.52f, 1.0f},
     {0.04f, 0.09f, 0.06f, 1.0f}},
    {{0.16f, 0.09f, 0.05f, kDefaultFillAlpha},
     {0.94f, 0.80f, 0.58f, 0.96f},
     {0.62f, 0.44f, 0.24f, 0.94f},
     {1.0f, 0.92f, 0.74f, 0.85f},
     {0.08f, 0.04f, 0.02f, 0.92f},
     {1.0f, 0.97f, 0.91f, 1.0f},
     {1.0f, 0.85f, 0.35f, 1.0f},
     {0.10f, 0.06f, 0.04f, 1.0f}},
    // Ornate 4..7: gilded parchment border variants over Stone, Blue, Green, Amber
    {{0.11f, 0.11f, 0.13f, 0.92f},
     {0.89f, 0.80f, 0.58f, 0.98f},
     {0.52f, 0.42f, 0.24f, 0.96f},
     {1.0f, 0.94f, 0.78f, 0.90f},
     {0.05f, 0.04f, 0.03f, 0.94f},
     {0.98f, 0.96f, 0.92f, 1.0f},
     {1.0f, 0.88f, 0.42f, 1.0f},
     {0.09f, 0.08f, 0.07f, 1.0f}},
    {{0.07f, 0.10f, 0.24f, 0.92f},
     {0.88f, 0.80f, 0.58f, 0.98f},
     {0.48f, 0.40f, 0.24f, 0.96f},
     {1.0f, 0.93f, 0.72f, 0.90f},
     {0.03f, 0.04f, 0.11f, 0.94f},
     {0.96f, 0.97f, 1.0f, 1.0f},
     {1.0f, 0.90f, 0.44f, 1.0f},
     {0.05f, 0.06f, 0.12f, 1.0f}},
    {{0.06f, 0.16f, 0.10f, 0.92f},
     {0.88f, 0.80f, 0.56f, 0.98f},
     {0.46f, 0.40f, 0.22f, 0.96f},
     {0.98f, 0.94f, 0.74f, 0.90f},
     {0.03f, 0.07f, 0.04f, 0.94f},
     {0.96f, 0.99f, 0.94f, 1.0f},
     {1.0f, 0.90f, 0.42f, 1.0f},
     {0.05f, 0.08f, 0.06f, 1.0f}},
    {{0.19f, 0.10f, 0.06f, 0.92f},
     {0.95f, 0.82f, 0.54f, 0.98f},
     {0.58f, 0.40f, 0.20f, 0.96f},
     {1.0f, 0.94f, 0.74f, 0.90f},
     {0.09f, 0.04f, 0.02f, 0.94f},
     {1.0f, 0.97f, 0.90f, 1.0f},
     {1.0f, 0.86f, 0.34f, 1.0f},
     {0.11f, 0.06f, 0.04f, 1.0f}},
}};

[[nodiscard]] ChromeRect ToNorm(const ViewportCanvas& c, ChromeRect logical) noexcept {
    return {c.X(logical.x), c.Y(logical.y), c.W(logical.w), c.H(logical.h)};
}

[[nodiscard]] u32 BindImage(sim::RenderFrameOutput& frame, const sim::RenderImage& img) {
    if (img.width == 0u || img.height == 0u || img.rgba.empty()) return 0u;
    frame.images.push_back({0.0f, 0.0f, 0.0f, 0.0f, img.width, img.height, {}, 0u, img.rgba});
    return static_cast<u32>(frame.images.size());
}

void EmitTexturedQuad(sim::RenderFrameOutput& frame, u32 tex, Vec2 a, Vec2 b, Vec2 uv0, Vec2 uv1, Vec4 tint,
                      u32 layer) {
    const Vec2 c{b.x, a.y};
    const Vec2 d{a.x, b.y};
    const Vec2 u{uv1.x, uv0.y};
    const Vec2 v{uv0.x, uv1.y};
    frame.triangles.push_back({a, c, d, tint, layer, tex, uv0, u, v, sim::BlendMode::Alpha});
    frame.triangles.push_back({c, b, d, tint, layer, tex, u, uv1, v, sim::BlendMode::Alpha});
}

void EmitUiSprite(ChromeDrawBuffer& out, u64 tex_id, ChromeRect rect, openbof::ColorRGBA tint, u32 layer,
                  Vec2 uv_min = {0.0f, 0.0f}, Vec2 uv_max = {1.0f, 1.0f}, bool flip_y = false) {
    if (tex_id == 0u || rect.w <= 0.0f || rect.h <= 0.0f) return;
    out.PushSprite(openbof::SpriteDraw{{rect.x, rect.y, 0.0f},
                                       {rect.w, rect.h},
                                       {0.0f, 0.0f},
                                       {uv_min.x, uv_min.y},
                                       {uv_max.x, uv_max.y},
                                       tint,
                                       tex_id,
                                       0u,
                                       layer,
                                       openbof::kBlendAlpha,
                                       false,
                                       flip_y,
                                       false,
                                       false,
                                       false});
}

[[nodiscard]] f32 OscillatePx(u32 tick, u32 period, f32 amplitude) noexcept {
    if (period == 0u) return 0.0f;
    const f32 phase = static_cast<f32>(tick % period) / static_cast<f32>(period);
    return std::sin(phase * kTwoPi) * amplitude;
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
    labels.push_back({x, y, height, label_storage.back().c_str(), color, layer});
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

NineSliceTextures BindUIArtNineSlice(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, WindowSkin skin) {
    NineSliceTextures tex{};
    const auto bind_slot = [&](usize idx) -> u64 {
        if (idx >= art.size()) return 0u;
        return static_cast<u64>(BindImage(frame, art[idx]));
    };

    const usize corners = std::to_underlying(UIArt::FrameCorners);
    const usize edges = std::to_underlying(UIArt::FrameEdges);
    tex.corner_tl = bind_slot(corners + 0u);
    tex.corner_tr = bind_slot(corners + 1u);
    tex.corner_bl = bind_slot(corners + 2u);
    tex.corner_br = bind_slot(corners + kSliceSlotBr);
    tex.edge_top = bind_slot(edges + 0u);
    tex.edge_bottom = bind_slot(edges + 1u);
    tex.edge_left = bind_slot(edges + 2u);
    tex.edge_right = bind_slot(edges + kSliceSlotBr);
    tex.window_swatch = bind_slot(std::to_underlying(UIArt::Window));
    tex.backdrop = bind_slot(std::to_underlying(UIArt::MenuBackdrop) + (skin.backdrop % kWindowBackdropCount));
    tex.cursor = bind_slot(std::to_underlying(UIArt::Cursor));
    tex.page_cursor = tex.cursor;
    return tex;
}

void DrawChromeBackdrop(ChromeDrawBuffer& out, WindowSkin skin, f32 ratio, const NineSliceTextures& textures,
                        u32 layer) {
    (void)ratio;
    const SkinPalette pal = LookupSkinPalette(skin);
    out.clear_color = pal.backdrop;
    if (textures.backdrop != 0u) {
        EmitUiSprite(out, textures.backdrop, {0.0f, 0.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, kBackdropTexAlpha}, layer);
    } else {
        out.PushQuad({0.0f, 0.0f, 1.0f, 1.0f}, pal.backdrop, layer);
    }
}

void DrawChromeWindow(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect logical_rect,
                      const NineSliceTextures& textures, u32 layer) {
    if (logical_rect.w <= 0.0f || logical_rect.h <= 0.0f) return;
    const SkinPalette pal = LookupSkinPalette(skin);

    // Interior fill + retail stone swatch texture if bound.
    out.PushQuad(ToNorm(canvas, logical_rect), pal.fill, layer);
    if (textures.window_swatch != 0u) {
        const f32 u0 = static_cast<f32>(skin.palette % kWindowPaletteCount) * kSwatchSliceUWidth;
        const f32 u1 = u0 + kSwatchSliceUWidth;
        EmitUiSprite(out, textures.window_swatch, ToNorm(canvas, logical_rect), {1.0f, 1.0f, 1.0f, kSwatchAlpha}, layer,
                     {u0, 0.0f}, {u1, 1.0f});
    }

    if (!textures.HasAllSlices()) return;

    const f32 cw = std::min(kCornerPx * 0.5f, logical_rect.w * 0.5f);
    const f32 ch = std::min(kCornerPx * 0.5f, logical_rect.h * 0.5f);
    const f32 iw = std::max(0.0f, logical_rect.w - 2.0f * cw);
    const f32 ih = std::max(0.0f, logical_rect.h - 2.0f * ch);
    const openbof::ColorRGBA frame_tint = skin.mode == WindowFrameMode::Ornate ? kWhite : pal.inner_edge;

    EmitUiSprite(out, textures.corner_tl, ToNorm(canvas, {logical_rect.x, logical_rect.y, cw, ch}), frame_tint,
                 layer + 1u);
    EmitUiSprite(out, textures.corner_tr, ToNorm(canvas, {logical_rect.x + cw + iw, logical_rect.y, cw, ch}),
                 frame_tint, layer + 1u);
    EmitUiSprite(out, textures.corner_bl, ToNorm(canvas, {logical_rect.x, logical_rect.y + ch + ih, cw, ch}),
                 frame_tint, layer + 1u);
    EmitUiSprite(out, textures.corner_br, ToNorm(canvas, {logical_rect.x + cw + iw, logical_rect.y + ch + ih, cw, ch}),
                 frame_tint, layer + 1u);

    if (iw > 0.0f) {
        EmitUiSprite(out, textures.edge_top, ToNorm(canvas, {logical_rect.x + cw, logical_rect.y, iw, ch}), frame_tint,
                     layer + 1u);
        EmitUiSprite(out, textures.edge_bottom, ToNorm(canvas, {logical_rect.x + cw, logical_rect.y + ch + ih, iw, ch}),
                     frame_tint, layer + 1u);
    }
    if (ih > 0.0f) {
        EmitUiSprite(out, textures.edge_left, ToNorm(canvas, {logical_rect.x, logical_rect.y + ch, cw, ih}), frame_tint,
                     layer + 1u);
        EmitUiSprite(out, textures.edge_right, ToNorm(canvas, {logical_rect.x + cw + iw, logical_rect.y + ch, cw, ih}),
                     frame_tint, layer + 1u);
    }
}

namespace {

void DrawRetailWindowSwatch(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, WindowSkin skin,
                            const ViewportCanvas& canvas, ChromeRect logical_rect, u32 layer) {
    const usize win_idx = std::to_underlying(UIArt::Window);
    if (win_idx >= art.size() || art[win_idx].width < static_cast<u32>(kSwatchPx) ||
        art[win_idx].height < static_cast<u32>(kSwatchPx)) {
        return;
    }
    const u32 swatch_tex = BindImage(frame, art[win_idx]);
    const u32 style = skin.palette % kWindowPaletteCount;
    const f32 u0 = static_cast<f32>(style) * kSwatchPx + kUvInset;
    const f32 u1 = u0 + kSwatchPx - 2.0f * kUvInset;
    const f32 v1 = kSwatchPx - kUvInset;
    const u32 cols = static_cast<u32>(std::ceil(logical_rect.w / kSwatchPx));
    const u32 rows = static_cast<u32>(std::ceil(logical_rect.h / kSwatchPx));
    for (u32 r = 0u; r < rows; ++r) {
        const f32 ry = logical_rect.y + static_cast<f32>(r) * kSwatchPx;
        const f32 rh = std::min(kSwatchPx, logical_rect.y + logical_rect.h - ry);
        for (u32 col = 0u; col < cols; ++col) {
            const f32 rx = logical_rect.x + static_cast<f32>(col) * kSwatchPx;
            const f32 rw = std::min(kSwatchPx, logical_rect.x + logical_rect.w - rx);
            EmitTexturedQuad(frame, swatch_tex, {canvas.X(rx), canvas.Y(ry)}, {canvas.X(rx + rw), canvas.Y(ry + rh)},
                             {u0, kUvInset},
                             {u0 + (u1 - u0) * (rw / kSwatchPx), kUvInset + (v1 - kUvInset) * (rh / kSwatchPx)},
                             {1.0f, 1.0f, 1.0f, kSwatchAlpha}, layer);
        }
    }
}

} // namespace

void DrawRetailWindow(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, WindowSkin skin,
                      const ViewportCanvas& canvas, ChromeRect logical_rect, u32 layer) {
    if (logical_rect.w <= 0.0f || logical_rect.h <= 0.0f) return;
    const SkinPalette pal = LookupSkinPalette(skin);
    const ChromeRect norm = ToNorm(canvas, logical_rect);
    frame.quads.push_back({norm.x,
                           norm.y,
                           norm.w,
                           norm.h,
                           {pal.fill.r, pal.fill.g, pal.fill.b, pal.fill.a},
                           0.0f,
                           layer,
                           sim::BlendMode::Alpha});

    DrawRetailWindowSwatch(frame, art, skin, canvas, logical_rect, layer);

    const usize corners = std::to_underlying(UIArt::FrameCorners);
    const usize edges = std::to_underlying(UIArt::FrameEdges);
    if (art.size() < edges + kSliceSideCount) return;

    const u32 tl = BindImage(frame, art[corners + 0u]);
    const u32 tr = BindImage(frame, art[corners + 1u]);
    const u32 bl = BindImage(frame, art[corners + 2u]);
    const u32 br = BindImage(frame, art[corners + kSliceSlotBr]);
    const u32 top = BindImage(frame, art[edges + 0u]);
    const u32 bot = BindImage(frame, art[edges + 1u]);
    const u32 left = BindImage(frame, art[edges + 2u]);
    const u32 right = BindImage(frame, art[edges + kSliceSlotBr]);
    if (tl == 0u || tr == 0u || bl == 0u || br == 0u || top == 0u || bot == 0u || left == 0u || right == 0u) return;

    const f32 fx0 = logical_rect.x - kFrameOverhangX;
    const f32 fy0 = logical_rect.y - kFrameOverhangTopY;
    const f32 fx1 = logical_rect.x + logical_rect.w + kFrameOverhangX;
    const f32 fy1 = logical_rect.y + logical_rect.h + kFrameOverhangBottomY;
    const f32 cw = std::min(kCornerPx, (fx1 - fx0) * 0.5f);
    const f32 ch = std::min(kCornerPx, (fy1 - fy0) * 0.5f);
    const Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
    const u32 border = layer + 1u;

    EmitTexturedQuad(frame, top, {canvas.X(fx0 + cw), canvas.Y(fy0)}, {canvas.X(fx1 - cw), canvas.Y(fy0 + kEdgePx)},
                     {kUvInset, kUvInset}, {kEdgePx - kUvInset, kEdgePx - kUvInset}, tint, border);
    EmitTexturedQuad(frame, bot, {canvas.X(fx0 + cw), canvas.Y(fy1 - kEdgePx)}, {canvas.X(fx1 - cw), canvas.Y(fy1)},
                     {kUvInset, kUvInset}, {kEdgePx - kUvInset, kEdgePx - kUvInset}, tint, border);
    EmitTexturedQuad(frame, left, {canvas.X(fx0), canvas.Y(fy0 + ch)}, {canvas.X(fx0 + kEdgePx), canvas.Y(fy1 - ch)},
                     {kUvInset, kUvInset}, {kEdgePx - kUvInset, kEdgePx - kUvInset}, tint, border);
    EmitTexturedQuad(frame, right, {canvas.X(fx1 - kEdgePx), canvas.Y(fy0 + ch)}, {canvas.X(fx1), canvas.Y(fy1 - ch)},
                     {kUvInset, kUvInset}, {kEdgePx - kUvInset, kEdgePx - kUvInset}, tint, border);

    const Vec2 c_uv1{kCornerPx - kUvInset, kCornerPx - kUvInset};
    EmitTexturedQuad(frame, tl, {canvas.X(fx0), canvas.Y(fy0)}, {canvas.X(fx0 + cw), canvas.Y(fy0 + ch)},
                     {kUvInset, kUvInset}, c_uv1, tint, border);
    EmitTexturedQuad(frame, tr, {canvas.X(fx1 - cw), canvas.Y(fy0)}, {canvas.X(fx1), canvas.Y(fy0 + ch)},
                     {kUvInset, kUvInset}, c_uv1, tint, border);
    EmitTexturedQuad(frame, bl, {canvas.X(fx0), canvas.Y(fy1 - ch)}, {canvas.X(fx0 + cw), canvas.Y(fy1)},
                     {kUvInset, kUvInset}, c_uv1, tint, border);
    EmitTexturedQuad(frame, br, {canvas.X(fx1 - cw), canvas.Y(fy1 - ch)}, {canvas.X(fx1), canvas.Y(fy1)},
                     {kUvInset, kUvInset}, c_uv1, tint, border);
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

void DrawHandCursor(ChromeDrawBuffer& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px, u32 tick,
                    const NineSliceTextures& textures, u32 layer) {
    if (!textures.HasCursor() || height_px <= 0.0f) return;
    const f32 bob_x = OscillatePx(tick, kHandBobPeriodTicks, kHandBobAmplitudePx);
    const f32 width_px = height_px * kHandAspect;
    EmitUiSprite(out, textures.cursor, ToNorm(canvas, {lx + bob_x, ly, width_px, height_px}), kWhite, layer);
}

void DrawPageCursor(ChromeDrawBuffer& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 size_px, u32 tick,
                    const NineSliceTextures& textures, u32 layer) {
    if (!textures.HasPageCursor() || size_px <= 0.0f) return;
    const u64 tex = textures.page_cursor != 0u ? textures.page_cursor : textures.cursor;
    const f32 bob_y = OscillatePx(tick, kPageBobPeriodTicks, kPageBobAmplitudePx);
    EmitUiSprite(out, tex, ToNorm(canvas, {lx, ly + bob_y, size_px, size_px}), kWhite, layer, {0.0f, 0.0f},
                 {1.0f, 1.0f}, true);
}

void DrawRetailHandCursor(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, const ViewportCanvas& canvas,
                          f32 lx, f32 ly, f32 height_px, u32 tick, u32 layer) {
    const usize idx = std::to_underlying(UIArt::Cursor);
    if (idx >= art.size() || height_px <= 0.0f) return;
    const auto& img = art[idx];
    const u32 tex = BindImage(frame, img);
    if (tex == 0u) return;
    const f32 bob_x = OscillatePx(tick, kHandBobPeriodTicks, kHandBobAmplitudePx);
    const f32 width_px = height_px * static_cast<f32>(img.width) / static_cast<f32>(img.height);
    EmitTexturedQuad(frame, tex, {canvas.X(lx + bob_x), canvas.Y(ly)},
                     {canvas.X(lx + bob_x + width_px), canvas.Y(ly + height_px)}, {0.0f, 0.0f},
                     {static_cast<f32>(img.width), static_cast<f32>(img.height)}, {1.0f, 1.0f, 1.0f, 1.0f}, layer);
}

void DrawRetailPageCursor(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, const ViewportCanvas& canvas,
                          f32 lx, f32 ly, f32 size_px, u32 tick, u32 layer) {
    const usize idx = std::to_underlying(UIArt::Cursor);
    if (idx >= art.size() || size_px <= 0.0f) return;
    const auto& img = art[idx];
    const u32 tex = BindImage(frame, img);
    if (tex == 0u) return;
    const f32 bob_y = OscillatePx(tick, kPageBobPeriodTicks, kPageBobAmplitudePx);
    EmitTexturedQuad(frame, tex, {canvas.X(lx), canvas.Y(ly + bob_y)},
                     {canvas.X(lx + size_px), canvas.Y(ly + bob_y + size_px)}, {0.0f, static_cast<f32>(img.height)},
                     {static_cast<f32>(img.width), 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, layer);
}

void DrawChromeText(ChromeDrawBuffer& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px, StrView text,
                    openbof::ColorRGBA color, u32 layer) {
    out.PushLabel(canvas.X(lx), canvas.Y(ly), canvas.H(height_px), text, color, layer);
}

void DrawChromeTabs(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect logical_rect,
                    Span<const StrView> titles, usize active_index, const NineSliceTextures& textures, u32 layer) {
    if (titles.empty()) return;
    const SkinPalette pal = LookupSkinPalette(skin);
    const f32 tab_w = logical_rect.w / static_cast<f32>(titles.size());
    for (usize i = 0u; i < titles.size(); ++i) {
        const bool active = (i == active_index);
        const ChromeRect cell{logical_rect.x + static_cast<f32>(i) * tab_w, logical_rect.y, tab_w - 1.0f,
                              logical_rect.h};
        if (active && textures.HasAllSlices()) {
            DrawChromeWindow(out, skin, canvas, cell, textures, layer);
        } else {
            const openbof::ColorRGBA bg =
                active
                    ? openbof::ColorRGBA{pal.inner_edge.r * kActiveTabTintScale, pal.inner_edge.g * kActiveTabTintScale,
                                         pal.inner_edge.b * kActiveTabTintScale, kActiveTabAlpha}
                    : pal.shadow;
            out.PushQuad(ToNorm(canvas, cell), bg, layer);
        }
        DrawChromeText(out, canvas, cell.x + kTabPaddingPx, cell.y + (cell.h - kTabFontPx) * 0.5f, kTabFontPx,
                       titles[i], active ? pal.accent : pal.text, layer + 1u);
    }
}

} // namespace bof3::ui
