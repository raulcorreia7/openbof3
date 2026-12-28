#include <bof3/render/ui/retail_ui_presenter.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3::ui {
namespace {

constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kSliceSlotBr = 3u;
constexpr f32 kCornerPx = 16.0f;
constexpr f32 kEdgePx = 8.0f;
constexpr f32 kSwatchPx = 16.0f;
constexpr f32 kFrameOverhangX = 3.0f;
constexpr f32 kFrameOverhangTopY = 4.0f;
constexpr f32 kFrameOverhangBottomY = 3.0f;
constexpr f32 kBackdropStripPx = 64.0f;
constexpr f32 kSwatchAlpha = 0.94f;
constexpr f32 kBackdropAlpha = 1.0f;
constexpr f32 kHandBobAmplitudePx = 2.5f;
constexpr f32 kPageBobAmplitudePx = 2.0f;
constexpr u32 kHandBobPeriodTicks = 24u;
constexpr u32 kPageBobPeriodTicks = 18u;
constexpr f32 kTwoPi = 6.28318530718f;
constexpr f32 kUvInsetPx = 0.05f;
constexpr f32 kTabFontPx = 7.5f;
constexpr f32 kTabInsetX = 6.0f;
constexpr f32 kHeaderPromptFontPx = 10.0f;
constexpr f32 kColonTopShiftRatio = 0.25f;
constexpr f32 kMaxBrightInk = 1.25f;
constexpr u32 kBlankGlyphCell = kFontAtlasRows * kFontAtlasColumns;
constexpr f32 kDarkInkLumaThreshold = 0.35f;
constexpr f32 kDarkInkChannel = 0.75f;
constexpr f32 kBrightInkGain = 1.18f;
constexpr f32 kEyeBandYRatio = 0.34f;
constexpr f32 kEyeBandHeightRatio = 0.09f;
constexpr f32 kEyeBandLeftRatio = 0.22f;
constexpr f32 kEyeBandWidthRatio = 0.56f;
constexpr f32 kMouthBandYRatio = 0.66f;
constexpr f32 kMouthBandLeftRatio = 0.36f;
constexpr f32 kMouthBandWidthRatio = 0.28f;
constexpr f32 kMouthMaxHeightRatio = 0.11f;
constexpr sdk::ColorRGBA kWhite{1.0f, 1.0f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kFrameTint{1.06f, 1.04f, 1.00f, 1.0f};
constexpr sdk::ColorRGBA kGaugeFrameColor{0.78f, 0.78f, 0.72f, 0.92f};
constexpr sdk::ColorRGBA kGaugeBgColor{0.04f, 0.05f, 0.08f, 0.95f};
constexpr sdk::ColorRGBA kEyelidColor{0.18f, 0.12f, 0.10f, 0.72f};
constexpr sdk::ColorRGBA kMouthColor{0.22f, 0.08f, 0.08f, 0.78f};

[[nodiscard]] ChromeRect ToNorm(const ViewportCanvas& c, ChromeRect r) noexcept {
    return {c.X(r.x), c.Y(r.y), c.W(r.w), c.H(r.h)};
}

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

[[nodiscard]] sdk::SpriteDraw MakeScreenSprite(u64 tex_id, ChromeRect norm_rect, sdk::ColorRGBA tint, u32 layer,
                                               Vec2 uv_min, Vec2 uv_max, bool mirror) noexcept {
    return sdk::SpriteDraw{
        .position = {norm_rect.x, norm_rect.y, 0.0f},
        .size = {norm_rect.w, norm_rect.h},
        .pivot = {0.0f, 0.0f},
        .uv_min = {uv_min.x, uv_min.y},
        .uv_max = {uv_max.x, uv_max.y},
        .color = tint,
        .texture_id = tex_id,
        .brightmap_id = 0u,
        .layer = layer,
        .blend = sdk::kBlendAlpha,
        .world_space = false,
        .mirror = mirror,
        .depth_test = false,
        .depth_write = false,
        .flash = false,
    };
}

void DrawClassicWindowFrame(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect r,
                            u32 border_layer) {
    constexpr f32 kLinePx = 1.0f;
    const SkinPalette pal = LookupSkinPalette(skin);
    // Outer 1px shadow outline.
    out.PushQuad(ToNorm(canvas, {r.x - kLinePx, r.y - kLinePx, r.w + 2.0f * kLinePx, kLinePx}), pal.shadow,
                 border_layer);
    out.PushQuad(ToNorm(canvas, {r.x - kLinePx, r.y + r.h, r.w + 2.0f * kLinePx, kLinePx}), pal.shadow, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x - kLinePx, r.y, kLinePx, r.h}), pal.shadow, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x + r.w, r.y, kLinePx, r.h}), pal.shadow, border_layer);
    // Inner 1px crisp beveled highlight (top/left) and bevel shade (bottom/right).
    out.PushQuad(ToNorm(canvas, {r.x, r.y, r.w, kLinePx}), pal.highlight, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x, r.y, kLinePx, r.h}), pal.highlight, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x, r.y + r.h - kLinePx, r.w, kLinePx}), pal.inner_edge, border_layer);
    out.PushQuad(ToNorm(canvas, {r.x + r.w - kLinePx, r.y, kLinePx, r.h}), pal.inner_edge, border_layer);
}

} // namespace

void UiDrawBatch::Clear() noexcept {
    sprites.clear();
    quads.clear();
    labels.clear();
    label_bytes.clear();
    label_offsets.clear();
    set_clear_color = false;
}

void UiDrawBatch::SetClearColor(sdk::ColorRGBA color) noexcept {
    clear_color = color;
    set_clear_color = true;
}

void UiDrawBatch::PushSprite(const sdk::SpriteDraw& sprite) {
    if (sprite.texture_id == 0u || sprite.size.x <= 0.0f || sprite.size.y <= 0.0f) return;
    sprites.push_back(sprite);
}

void UiDrawBatch::PushQuad(ChromeRect norm_rect, sdk::ColorRGBA color, u32 layer) {
    if (norm_rect.w <= 0.0f || norm_rect.h <= 0.0f) return;
    quads.push_back({norm_rect.x, norm_rect.y, norm_rect.w, norm_rect.h, color, layer});
}

void UiDrawBatch::PushLabel(f32 norm_x, f32 norm_y, f32 norm_height, StrView text, sdk::ColorRGBA color, u32 layer) {
    if (text.empty() || norm_height <= 0.0f) return;
    constexpr usize kInitialLabelBytes = 4096u;
    if (label_bytes.capacity() == 0u) label_bytes.reserve(kInitialLabelBytes);
    const char* prev_data = label_bytes.data();
    const usize offset = label_bytes.size();
    label_bytes.insert(label_bytes.end(), text.begin(), text.end());
    label_bytes.push_back('\0');
    label_offsets.push_back(offset);
    if (label_bytes.data() != prev_data) {
        for (usize i = 0u; i < labels.size(); ++i) {
            labels[i].text = label_bytes.data() + label_offsets[i];
        }
    }
    labels.push_back({norm_x, norm_y, norm_height, label_bytes.data() + offset, color, layer});
}

bool UiDrawBatch::Submit(const sdk::HostServiceTable* services) const noexcept {
    const sdk::HostServices host{services};
    bool ok = true;
    if (!sprites.empty()) {
        if (!host.Render().DrawSprites(sprites.data(), sprites.size())) ok = false;
    }
    if (set_clear_color || !quads.empty()) {
        sdk::DrawList2D list{};
        list.clear_color = clear_color;
        list.quads = quads.empty() ? nullptr : quads.data();
        list.quad_count = quads.size();
        if (!host.Presentation().Draw2D(&list)) ok = false;
    }
    return ok;
}

bool RetailUiPresenter::Upload(const sdk::HostServiceTable* services, Span<const sim::RenderImage> art) {
    Unload(services);
    const sdk::HostServices host{services};
    if (!host.Render().Available()) return false;

    const usize count = std::min(art.size(), m_textures.size());
    for (usize i = 0u; i < count; ++i) {
        const auto& img = art[i];
        const usize expected = usize{img.width} * img.height * kRgbaBytesPerPixel;
        if (img.width == 0u || img.height == 0u || img.rgba.size() != expected) continue;

        const u64 tex_id = kTextureIdBase + static_cast<u64>(i);
        const sdk::TextureUpload upload{
            .id = tex_id,
            .width = img.width,
            .height = img.height,
            .rgba8 = reinterpret_cast<const u8*>(img.rgba.data()),
            .byte_count = img.rgba.size(),
            .nearest = true,
            .format = sdk::kTextureFormatRGBA8,
            .row_pitch_align = 0u,
        };
        if (host.Render().UploadTexture(upload)) {
            m_textures[i] = {tex_id, img.width, img.height};
            ++m_uploaded_count;
        }
    }

    const usize latin_idx = std::to_underlying(UIArt::Latin);
    if (latin_idx < art.size()) {
        m_font_metrics = BuildFontMetrics(art[latin_idx]);
    }
    return m_uploaded_count > 0u;
}

bool RetailUiPresenter::Upload(const sdk::HostServiceTable* services, const GameContent& content) {
    return Upload(services, content.art);
}

u64 RetailUiPresenter::UploadDynamic(const sdk::HostServiceTable* services, u64 slot_index,
                                     const sim::RenderImage& image) noexcept {
    const sdk::HostServices host{services};
    const usize expected = usize{image.width} * image.height * kRgbaBytesPerPixel;
    if (!host.Render().Available() || image.width == 0u || image.height == 0u || image.rgba.size() != expected) {
        return 0u;
    }
    const u64 tex_id = kDynamicTextureIdBase + slot_index;
    const sdk::TextureUpload upload{
        .id = tex_id,
        .width = image.width,
        .height = image.height,
        .rgba8 = reinterpret_cast<const u8*>(image.rgba.data()),
        .byte_count = image.rgba.size(),
        .nearest = true,
        .format = sdk::kTextureFormatRGBA8,
        .row_pitch_align = 0u,
    };
    return host.Render().UploadTexture(upload) ? tex_id : 0u;
}

void RetailUiPresenter::Unload(const sdk::HostServiceTable* services) noexcept {
    (void)services;
    m_textures.fill({});
    m_font_metrics = {};
    m_uploaded_count = 0u;
}

bool RetailUiPresenter::HasRetailChrome() const noexcept {
    return NineSlice(SkinFromIndex(0u, 0u)).HasAllSlices() && TextureId(UIArt::Window) != 0u;
}

u64 RetailUiPresenter::TextureId(UIArt art_slot, usize offset) const noexcept {
    const usize idx = std::to_underlying(art_slot) + offset;
    return idx < m_textures.size() ? m_textures[idx].id : 0u;
}

UVec2 RetailUiPresenter::TextureSize(UIArt art_slot, usize offset) const noexcept {
    const usize idx = std::to_underlying(art_slot) + offset;
    if (idx >= m_textures.size()) return {0u, 0u};
    return {m_textures[idx].width, m_textures[idx].height};
}

NineSliceTextures RetailUiPresenter::NineSlice(WindowSkin skin) const noexcept {
    NineSliceTextures tex{};
    tex.corner_tl = TextureId(UIArt::FrameCorners, 0u);
    tex.corner_tr = TextureId(UIArt::FrameCorners, 1u);
    tex.corner_bl = TextureId(UIArt::FrameCorners, 2u);
    tex.corner_br = TextureId(UIArt::FrameCorners, kSliceSlotBr);
    tex.edge_top = TextureId(UIArt::FrameEdges, 0u);
    tex.edge_bottom = TextureId(UIArt::FrameEdges, 1u);
    tex.edge_left = TextureId(UIArt::FrameEdges, 2u);
    tex.edge_right = TextureId(UIArt::FrameEdges, kSliceSlotBr);
    tex.window_swatch = TextureId(UIArt::Window);
    tex.backdrop = TextureId(UIArt::MenuBackdrop, skin.backdrop % kWindowBackdropCount);
    tex.cursor = TextureId(UIArt::Cursor);
    tex.page_cursor = tex.cursor;
    return tex;
}

u64 RetailUiPresenter::PortraitTextureId(PortraitActor actor) const noexcept {
    const usize idx = std::min<usize>(static_cast<usize>(actor), kPortraitActorCount - 1u);
    return TextureId(UIArt::Portraits, idx);
}

u64 RetailUiPresenter::CommandIconTextureId(usize icon_index) const noexcept {
    if (icon_index >= kCommandIconCount) return 0u;
    return TextureId(UIArt::Commands, icon_index);
}

ViewportCanvas RetailUiPresenter::MakeCanvas(u32 viewport_w, u32 viewport_h) noexcept {
    const f32 ratio = (viewport_w > 0u && viewport_h > 0u) ? static_cast<f32>(viewport_w) / static_cast<f32>(viewport_h)
                                                           : kDefaultViewportAspectRatio;
    return MakeViewportCanvas(ratio);
}

bool RetailUiPresenter::DrawArtSprite(UiDrawBatch& out, UIArt art_slot, usize offset, const ViewportCanvas& canvas,
                                      ChromeRect logical_rect, sdk::ColorRGBA tint, u32 layer, Vec2 uv_min, Vec2 uv_max,
                                      bool mirror) const {
    const u64 tex = TextureId(art_slot, offset);
    if (tex == 0u) return false;
    return DrawTextureSprite(out, tex, canvas, logical_rect, tint, layer, uv_min, uv_max, mirror);
}

bool RetailUiPresenter::DrawTextureSprite(UiDrawBatch& out, u64 texture_id, const ViewportCanvas& canvas,
                                          ChromeRect logical_rect, sdk::ColorRGBA tint, u32 layer, Vec2 uv_min,
                                          Vec2 uv_max, bool mirror) {
    if (texture_id == 0u || logical_rect.w <= 0.0f || logical_rect.h <= 0.0f) return false;
    out.PushSprite(MakeScreenSprite(texture_id, ToNorm(canvas, logical_rect), tint, layer, uv_min, uv_max, mirror));
    return true;
}

void RetailUiPresenter::DrawBackdrop(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, u32 layer) const {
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

namespace {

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

void RetailUiPresenter::DrawWindow(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas,
                                   ChromeRect logical_rect, u32 layer) const {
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
    DrawWindow(out, skin, canvas, {kRetailMenuHeaderX, kRetailMenuHeaderY, kRetailMenuHeaderW, kRetailMenuHeaderH},
               layer);
    if (!prompt.empty()) {
        const SkinPalette pal = LookupSkinPalette(skin);
        DrawText(out, canvas, kRetailMenuPromptX, kRetailMenuPromptY, kHeaderPromptFontPx, prompt, pal.text, layer + 2u,
                 viewport_w, viewport_h);
    }
}

namespace {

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
            const Vec2 uv0{static_cast<f32>(col_x) * inv_w, static_cast<f32>(row_y) * inv_h};
            const Vec2 uv1{static_cast<f32>(col_x + gm.width) * inv_w,
                           static_cast<f32>(row_y + kFontCellHeightPx) * inv_h};
            out.PushSprite(MakeScreenSprite(
                latin_tex, ToPixelSnappedNorm(canvas, {pen_x, ly, gw, height_px}, viewport_w, viewport_h), ink, layer,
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

bool RetailUiPresenter::DrawPortrait(UiDrawBatch& out, const ViewportCanvas& canvas,
                                     const PortraitExpressionState& expr, f32 lx, f32 ly, f32 height_px, u32 tick,
                                     u32 layer) const {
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

bool RetailUiPresenter::ScreenToLogical320x240(f32 screen_x, f32 screen_y, u32 viewport_w, u32 viewport_h,
                                               Vec2& out_logical) noexcept {
    if (viewport_w == 0u || viewport_h == 0u) return false;
    const ViewportCanvas c = MakeCanvas(viewport_w, viewport_h);
    if (c.width <= 0.0f || c.height <= 0.0f) return false;
    const f32 norm_x = screen_x / static_cast<f32>(viewport_w);
    const f32 norm_y = screen_y / static_cast<f32>(viewport_h);
    out_logical.x = ((norm_x - c.origin_x) / c.width) * c.logical_width;
    out_logical.y = ((norm_y - c.origin_y) / c.height) * c.logical_height;
    return out_logical.x >= c.VisibleMinX() && out_logical.x <= c.VisibleMaxX() && out_logical.y >= 0.0f &&
           out_logical.y <= c.logical_height;
}

::core::Opt<u32> RetailUiPresenter::HitTestLogical(Span<const HitRect> rects, Vec2 logical_pos) noexcept {
    for (const HitRect& hr : rects) {
        const auto& r = hr.logical_rect;
        if (logical_pos.x >= r.x && logical_pos.x < r.x + r.w && logical_pos.y >= r.y && logical_pos.y < r.y + r.h) {
            return hr.id;
        }
    }
    return {};
}

::core::Opt<u32> RetailUiPresenter::HitTestScreen(Span<const HitRect> rects, f32 screen_x, f32 screen_y, u32 viewport_w,
                                                  u32 viewport_h) noexcept {
    Vec2 logical{};
    if (!ScreenToLogical320x240(screen_x, screen_y, viewport_w, viewport_h, logical)) return {};
    return HitTestLogical(rects, logical);
}

bool RetailUiPresenter::DrawCommandIcon(UiDrawBatch& out, usize icon_index, const ViewportCanvas& canvas,
                                        ChromeRect logical_rect, sdk::ColorRGBA tint, u32 layer) const {
    const u64 tex = CommandIconTextureId(icon_index);
    if (tex == 0u) return false;
    return DrawTextureSprite(out, tex, canvas, logical_rect, tint, layer);
}

} // namespace bof3::ui
