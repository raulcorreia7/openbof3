#pragma once

// GPU-uploaded retail UI presenter for BOF3 domain controllers (Title, Dialogue, CampMenu, Inn, Shop, Battle).
// Uploads decoded retail PS1 disc UIArt textures via HostServiceTable::render::upload_texture and emits
// textured SpriteDraws (9-slice windows, tiled stone/wood swatches, proportional Latin bitmap font,
// 4bpp speaker/character portraits, animated white-glove cursors, and CommandRing icons).
// Zero untextured gray vector window rectangles in retail mode.

#include <bof3/assets/schema/content.hpp>
#include <bof3/assets/schema/ui_art.hpp>
#include <bof3/render/ui/bitmap_font.hpp>
#include <bof3/render/ui/portrait_atlas.hpp>
#include <bof3/render/ui/window_chrome.hpp>
#include <engine/core/math.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <sdk/contract.hpp>
#include <utility>
#include <vector>

namespace bof3::ui {

using ::core::f32;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::usize;
using ::core::UVec2;
using ::core::Vec2;

// Retail 320x240 menu layout geometry constants (matching PS1 retail coordinates).
inline constexpr f32 kRetailMenuHeaderX = 20.0f;
inline constexpr f32 kRetailMenuHeaderY = 18.0f;
inline constexpr f32 kRetailMenuHeaderW = 280.0f;
inline constexpr f32 kRetailMenuHeaderH = 19.0f;
inline constexpr f32 kRetailMenuPromptX = 28.0f;
inline constexpr f32 kRetailMenuPromptY = 22.0f;
inline constexpr f32 kRetailZennyWindowX = 98.0f;
inline constexpr f32 kRetailZennyWindowY = 40.0f;
inline constexpr f32 kRetailZennyWindowW = 101.0f;
inline constexpr f32 kRetailZennyWindowH = 16.0f;
inline constexpr f32 kRetailPlayTimeWindowW = 85.0f;
inline constexpr f32 kRetailPlayTimeWindowH = 16.0f;
inline constexpr f32 kRetailCharWindowW = 125.0f;
inline constexpr f32 kRetailCharWindowH = 48.0f;
inline constexpr f32 kRetailInventoryWindowW = 153.0f;
inline constexpr f32 kRetailInventoryWindowH = 154.0f;
inline constexpr f32 kRetailSaveSlotX = 32.0f;
inline constexpr f32 kRetailSaveSlotY = 48.0f;
inline constexpr f32 kRetailSaveSlotW = 200.0f;
inline constexpr f32 kRetailSaveSlotH = 48.0f;

// Per-frame UI draw batch submitted directly to HostServiceTable::render::draw_sprites + draw_2d.
struct UiDrawBatch {
    std::vector<sdk::SpriteDraw> sprites{};
    std::vector<sdk::Quad2D> quads{};
    std::vector<sdk::Label2D> labels{};
    std::vector<char> label_bytes{};
    std::vector<usize> label_offsets{};
    sdk::ColorRGBA clear_color{0.0f, 0.0f, 0.0f, 1.0f};
    bool set_clear_color = false;

    void Clear() noexcept;
    void SetClearColor(sdk::ColorRGBA color) noexcept;
    void PushSprite(const sdk::SpriteDraw& sprite);
    void PushQuad(ChromeRect norm_rect, sdk::ColorRGBA color, u32 layer);
    void PushLabel(f32 norm_x, f32 norm_y, f32 norm_height, StrView text, sdk::ColorRGBA color, u32 layer);

    // Submits accumulated textured sprites and 2D overlays through HostServiceTable.
    bool Submit(const sdk::HostServiceTable* services) const noexcept;
};

class UICanvas {
public:
    static constexpr u64 kTextureIdBase = 0xB0F3'0100'0000ULL;
    static constexpr u64 kDynamicTextureIdBase = 0xB0F3'0200'0000ULL;
    static constexpr usize kCommandIconCount = 14u;

    // Uploads all valid UIArt RGBA8 textures via HostServiceTable::render::upload_texture
    // and calibrates proportional BitmapFontMetrics from UIArt::Latin.
    bool Upload(const sdk::HostServiceTable* services, Span<const sim::RenderImage> art);
    bool Upload(const sdk::HostServiceTable* services, const GameContent& content);

    // Uploads a dynamic RGBA8 image (e.g., spinning Ryu sprite or decoded FMV frame) to a stable slot ID.
    [[nodiscard]] static u64 UploadDynamic(const sdk::HostServiceTable* services, u64 slot_index,
                                           const sim::RenderImage& image) noexcept;

    // Clears cached GPU texture handles and resets state on module unload.
    void Unload(const sdk::HostServiceTable* services = nullptr) noexcept;

    [[nodiscard]] bool IsUploaded() const noexcept { return m_uploaded_count > 0u; }
    [[nodiscard]] bool HasRetailChrome() const noexcept;
    [[nodiscard]] bool HasFontAtlas() const noexcept { return TextureId(UIArt::Latin) != 0u; }
    [[nodiscard]] u32 UploadedCount() const noexcept { return m_uploaded_count; }
    [[nodiscard]] u64 TextureId(UIArt art_slot, usize offset = 0u) const noexcept;
    [[nodiscard]] UVec2 TextureSize(UIArt art_slot, usize offset = 0u) const noexcept;
    [[nodiscard]] NineSliceTextures NineSlice(WindowSkin skin) const noexcept;
    [[nodiscard]] const BitmapFontMetrics& FontMetrics() const noexcept { return m_font_metrics; }
    [[nodiscard]] u64 PortraitTextureId(PortraitActor actor) const noexcept;
    [[nodiscard]] u64 CommandIconTextureId(usize icon_index) const noexcept;

    // Maps the 320x240 retail virtual canvas into 4:3 / widescreen normalized viewport space.
    [[nodiscard]] static ViewportCanvas MakeCanvas(u32 viewport_w, u32 viewport_h) noexcept;

    // Emits a textured SpriteDraw for any uploaded UIArt slot.
    bool DrawArtSprite(UiDrawBatch& out, UIArt art_slot, usize offset, const ViewportCanvas& canvas,
                       ChromeRect logical_rect, sdk::ColorRGBA tint = {1.0f, 1.0f, 1.0f, 1.0f},
                       u32 layer = kDefaultWindowLayer, Vec2 uv_min = {0.0f, 0.0f}, Vec2 uv_max = {1.0f, 1.0f},
                       bool mirror = false) const;

    // Emits a textured SpriteDraw for a pre-uploaded texture handle (e.g. UploadDynamic).
    static bool DrawTextureSprite(UiDrawBatch& out, u64 texture_id, const ViewportCanvas& canvas,
                                  ChromeRect logical_rect, sdk::ColorRGBA tint = {1.0f, 1.0f, 1.0f, 1.0f},
                                  u32 layer = kDefaultWindowLayer, Vec2 uv_min = {0.0f, 0.0f},
                                  Vec2 uv_max = {1.0f, 1.0f}, bool mirror = false);

    // Tiles the retail MenuBackdrop strip across the 320x240 virtual canvas.
    void DrawBackdrop(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas,
                      u32 layer = kDefaultBackdropLayer) const;

    // Emits a retail 9-slice window (tiled UIArt::Window swatch + tiled 8px FrameEdges + 16px FrameCorners).
    // ZERO untextured gray vector rectangles in retail mode.
    void DrawWindow(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect logical_rect,
                    u32 layer = kDefaultWindowLayer) const;

    // Draws the standard retail header bar at (20, 18, 280, 19) with optional prompt text at (28, 22).
    void DrawHeaderBar(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, StrView prompt = {},
                       u32 layer = kDefaultWindowLayer, u32 viewport_w = 640u, u32 viewport_h = 480u) const;

    // Emits proportional bitmap glyph quads from uploaded UIArt::Latin.
    u32 DrawText(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px, StrView text,
                 sdk::ColorRGBA color = {1.0f, 1.0f, 1.0f, 1.0f}, u32 layer = kDefaultTextLayer, u32 viewport_w = 640u,
                 u32 viewport_h = 480u) const;

    // Emits the animated retail white-glove hand cursor (UIArt::Cursor).
    void DrawHandCursor(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px, u32 tick,
                        u32 layer = kDefaultCursorLayer) const;

    // Emits the animated retail page-advance cursor (UIArt::Cursor flipped vertically).
    void DrawPageCursor(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 size_px, u32 tick,
                        u32 layer = kDefaultCursorLayer) const;

    // Emits a 40x48 4bpp speaker/character portrait with FacialMood, eye-blink, and lip-sync viseme overlays.
    bool DrawPortrait(UiDrawBatch& out, const ViewportCanvas& canvas, const PortraitExpressionState& expr, f32 lx,
                      f32 ly, f32 height_px, u32 tick, u32 layer = kDefaultWindowLayer + 2u) const;

    // Emits an HP/AP bar gauge inside a retail window.
    static void DrawGauge(UiDrawBatch& out, const ViewportCanvas& canvas, ChromeRect logical_rect, f32 fill_ratio,
                          sdk::ColorRGBA fill_color, u32 layer = kDefaultGaugeLayer);

    // Emits a textured retail tab bar (e.g., 7-tab Camp Menu or Port 1/2 MemoryCardBrowser).
    void DrawTabs(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect logical_rect,
                  Span<const StrView> titles, usize active_index, u32 layer = kDefaultTabsLayer, u32 viewport_w = 640u,
                  u32 viewport_h = 480u) const;

    // Contextual footer control-hint strip (e.g. "[L1/R1] Tab  [X] Confirm  [O] Back").
    struct FooterHint {
        StrView button{};
        StrView label{};
    };
    void DrawFooterHints(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, Span<const FooterHint> hints,
                         u32 layer = kDefaultWindowLayer + 2u, u32 viewport_w = 640u, u32 viewport_h = 480u) const;

    // Shared 320x240 logical pointer hit-testing for 4:3 and widescreen viewports.
    struct HitRect {
        u32 id = 0u;
        ChromeRect logical_rect{};
    };
    [[nodiscard]] static bool ScreenToLogical320x240(f32 screen_x, f32 screen_y, u32 viewport_w, u32 viewport_h,
                                                     Vec2& out_logical) noexcept;
    [[nodiscard]] static ::core::Opt<u32> HitTestLogical(Span<const HitRect> rects, Vec2 logical_pos) noexcept;
    [[nodiscard]] static ::core::Opt<u32> HitTestScreen(Span<const HitRect> rects, f32 screen_x, f32 screen_y,
                                                        u32 viewport_w, u32 viewport_h) noexcept;

    // Emits one of the 14 retail CommandRing disc icons from UIArt::Commands.
    bool DrawCommandIcon(UiDrawBatch& out, usize icon_index, const ViewportCanvas& canvas, ChromeRect logical_rect,
                         sdk::ColorRGBA tint = {1.0f, 1.0f, 1.0f, 1.0f}, u32 layer = kDefaultCursorLayer) const;

private:
    struct TextureSlot {
        u64 id = 0u;
        u32 width = 0u;
        u32 height = 0u;
    };

    std::array<TextureSlot, std::to_underlying(UIArt::Count)> m_textures{};
    BitmapFontMetrics m_font_metrics{};
    u32 m_uploaded_count = 0u;
};

using RetailUiPresenter = UICanvas;
} // namespace bof3::ui
