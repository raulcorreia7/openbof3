#pragma once

#include <bof3/assets/schema/content.hpp>
#include <bof3/assets/schema/ui_art.hpp>
#include <bof3/render/ui/bitmap_font.hpp>
#include <bof3/render/ui/portrait_atlas.hpp>
#include <bof3/render/ui/window_chrome.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/input_glyphs.hpp>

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

    bool Submit(const sdk::HostServiceTable* services) const noexcept;
};

class UICanvas {
public:
    static constexpr u64 kTextureIdBase = 0xB0F3'0100'0000ULL;
    static constexpr u64 kDynamicTextureIdBase = 0xB0F3'0200'0000ULL;
    static constexpr usize kCommandIconCount = 14u;

    bool Upload(const sdk::HostServiceTable* services, Span<const sim::RenderImage> art);
    bool Upload(const sdk::HostServiceTable* services, const GameContent& content);

    [[nodiscard]] static u64 UploadDynamic(const sdk::HostServiceTable* services, u64 slot_index,
                                           const sim::RenderImage& image) noexcept;

    void Unload(const sdk::HostServiceTable* services = nullptr) noexcept;

    [[nodiscard]] bool IsUploaded() const noexcept { return m_uploaded_count > 0u; }
    [[nodiscard]] bool HasRetailChrome() const noexcept;
    [[nodiscard]] bool HasFontAtlas() const noexcept { return TextureId(UIArt::Latin) != 0u; }
    [[nodiscard]] u32 UploadedCount() const noexcept { return m_uploaded_count; }
    [[nodiscard]] u64 TextureId(UIArt art_slot, usize offset = 0u) const noexcept;
    [[nodiscard]] UVec2 TextureSize(UIArt art_slot, usize offset = 0u) const noexcept;
    [[nodiscard]] NineSliceTextures NineSlice(WindowSkin skin) const noexcept;
    [[nodiscard]] const BitmapFontMetrics& FontMetrics() const noexcept { return m_font_metrics; }
    void SetGlyphFamily(sim::InputGlyphFamily family) noexcept { m_glyph_family = family; }
    [[nodiscard]] sim::InputGlyphFamily GlyphFamily() const noexcept { return m_glyph_family; }
    [[nodiscard]] f32 MeasureButtonGlyphPx(sim::InputActionGlyph action, f32 height_px) const noexcept;
    f32 DrawButtonGlyph(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px,
                        sim::InputActionGlyph action, u32 layer = kDefaultTextLayer, u32 viewport_w = 640u,
                        u32 viewport_h = 480u) const;
    [[nodiscard]] u64 PortraitTextureId(PortraitActor actor) const noexcept;
    [[nodiscard]] u64 CommandIconTextureId(usize icon_index) const noexcept;

    [[nodiscard]] static ViewportCanvas MakeCanvas(u32 viewport_w, u32 viewport_h) noexcept;

    bool DrawArtSprite(UiDrawBatch& out, UIArt art_slot, usize offset, const ViewportCanvas& canvas,
                       ChromeRect logical_rect, sdk::ColorRGBA tint = {1.0f, 1.0f, 1.0f, 1.0f},
                       u32 layer = kDefaultWindowLayer, Vec2 uv_min = {0.0f, 0.0f}, Vec2 uv_max = {1.0f, 1.0f},
                       bool mirror = false) const;

    static bool DrawTextureSprite(UiDrawBatch& out, u64 texture_id, const ViewportCanvas& canvas,
                                  ChromeRect logical_rect, sdk::ColorRGBA tint = {1.0f, 1.0f, 1.0f, 1.0f},
                                  u32 layer = kDefaultWindowLayer, Vec2 uv_min = {0.0f, 0.0f},
                                  Vec2 uv_max = {1.0f, 1.0f}, bool mirror = false);

    void DrawBackdrop(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas,
                      u32 layer = kDefaultBackdropLayer) const;

    void DrawWindow(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect logical_rect,
                    u32 layer = kDefaultWindowLayer) const;

    void DrawHeaderBar(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, StrView prompt = {},
                       u32 layer = kDefaultWindowLayer, u32 viewport_w = 640u, u32 viewport_h = 480u) const;

    u32 DrawText(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px, StrView text,
                 sdk::ColorRGBA color = {1.0f, 1.0f, 1.0f, 1.0f}, u32 layer = kDefaultTextLayer, u32 viewport_w = 640u,
                 u32 viewport_h = 480u) const;

    void DrawHandCursor(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 height_px, u32 tick,
                        u32 layer = kDefaultCursorLayer) const;

    void DrawPageCursor(UiDrawBatch& out, const ViewportCanvas& canvas, f32 lx, f32 ly, f32 size_px, u32 tick,
                        u32 layer = kDefaultCursorLayer) const;

    bool DrawPortrait(UiDrawBatch& out, const ViewportCanvas& canvas, const PortraitExpressionState& expr, f32 lx,
                      f32 ly, f32 height_px, u32 tick, u32 layer = kDefaultWindowLayer + 2u) const;

    static void DrawGauge(UiDrawBatch& out, const ViewportCanvas& canvas, ChromeRect logical_rect, f32 fill_ratio,
                          sdk::ColorRGBA fill_color, u32 layer = kDefaultGaugeLayer);

    void DrawTabs(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, ChromeRect logical_rect,
                  Span<const StrView> titles, usize active_index, u32 layer = kDefaultTabsLayer, u32 viewport_w = 640u,
                  u32 viewport_h = 480u) const;

    struct FooterHint {
        StrView button{};
        StrView label{};
    };
    void DrawFooterHints(UiDrawBatch& out, WindowSkin skin, const ViewportCanvas& canvas, Span<const FooterHint> hints,
                         u32 layer = kDefaultWindowLayer + 2u, u32 viewport_w = 640u, u32 viewport_h = 480u) const;

    struct HitRect {
        u32 id = 0u;
        ChromeRect logical_rect{};
    };
    [[nodiscard]] static bool ScreenToLogical320x240(f32 screen_x, f32 screen_y, u32 viewport_w, u32 viewport_h,
                                                     Vec2& out_logical) noexcept;
    [[nodiscard]] static ::core::Opt<u32> HitTestLogical(Span<const HitRect> rects, Vec2 logical_pos) noexcept;
    [[nodiscard]] static ::core::Opt<u32> HitTestScreen(Span<const HitRect> rects, f32 screen_x, f32 screen_y,
                                                        u32 viewport_w, u32 viewport_h) noexcept;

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
    sim::InputGlyphFamily m_glyph_family = sim::InputGlyphFamily::DualSymbols;
    u32 m_uploaded_count = 0u;
};

using RetailUiPresenter = UICanvas;

void SetNativeUiReplacedScreens(u32 replaced_screens_mask, bool vanilla) noexcept;
void SetNativeUiActiveScreenBit(u32 screen_bit) noexcept;
[[nodiscard]] bool ShouldRenderNativeUiScreen(u32 screen_bit) noexcept;
} // namespace bof3::ui
