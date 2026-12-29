#include <bof3/render/ui/retail_ui_presenter.hpp>

#include "ui_presenter_internal.hpp"

#include <algorithm>
#include <utility>

namespace bof3::ui {
namespace {

constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kSliceSlotBr = 3u;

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
    out.PushSprite(detail::MakeScreenSprite(texture_id, detail::ToNorm(canvas, logical_rect), tint, layer, uv_min,
                                            uv_max, mirror));
    return true;
}

bool RetailUiPresenter::DrawCommandIcon(UiDrawBatch& out, usize icon_index, const ViewportCanvas& canvas,
                                        ChromeRect logical_rect, sdk::ColorRGBA tint, u32 layer) const {
    const u64 tex = CommandIconTextureId(icon_index);
    if (tex == 0u) return false;
    return DrawTextureSprite(out, tex, canvas, logical_rect, tint, layer);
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

} // namespace bof3::ui
