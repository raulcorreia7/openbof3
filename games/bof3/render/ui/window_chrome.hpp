#pragma once

#include <bof3/assets/schema/ui_art.hpp>
#include <engine/core/strings.hpp>
#include <openbof/contract.hpp>

#include <deque>
#include <vector>

namespace bof3::ui {

using ::core::cstr;
using ::core::f32;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::u8;

inline constexpr u8 kWindowPaletteCount = 4u;
inline constexpr u8 kWindowModeCount = 2u;
inline constexpr u8 kWindowSkinCount = kWindowPaletteCount * kWindowModeCount;
inline constexpr u8 kWindowBackdropCount = 4u;

enum class WindowFrameMode : u8 {
    Classic = 0,
    Ornate = 1,
};

struct WindowSkin {
    u8 palette = 0u;
    WindowFrameMode mode = WindowFrameMode::Classic;
    u8 backdrop = 0u;

    [[nodiscard]] constexpr u8 Index() const noexcept {
        return static_cast<u8>((palette % kWindowPaletteCount) +
                               (mode == WindowFrameMode::Ornate ? kWindowPaletteCount : 0u));
    }
};

struct SkinPalette {
    openbof::ColorRGBA fill;
    openbof::ColorRGBA inner_edge;
    openbof::ColorRGBA outer_edge;
    openbof::ColorRGBA highlight;
    openbof::ColorRGBA shadow;
    openbof::ColorRGBA text;
    openbof::ColorRGBA accent;
    openbof::ColorRGBA backdrop;
};

struct ChromeRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
};

inline constexpr openbof::ColorRGBA kDefaultClearColor{0.03f, 0.04f, 0.08f, 1.0f};
inline constexpr u32 kDefaultBackdropLayer = 4u;
inline constexpr u32 kDefaultWindowLayer = 10u;
inline constexpr u32 kDefaultGaugeLayer = 14u;
inline constexpr u32 kDefaultTextLayer = 20u;
inline constexpr u32 kDefaultCursorLayer = 22u;
inline constexpr u32 kDefaultTabsLayer = 12u;

struct ChromeDrawBuffer {
    std::vector<openbof::Quad2D> quads;
    std::vector<openbof::Label2D> labels;
    std::vector<openbof::SpriteDraw> sprites;
    std::deque<Str> label_storage;
    openbof::ColorRGBA clear_color = kDefaultClearColor;

    void Clear() noexcept;
    void PushQuad(ChromeRect rect, openbof::ColorRGBA color, u32 layer);
    void PushLabel(f32 x, f32 y, f32 height, StrView text, openbof::ColorRGBA color, u32 layer);
    void PushSprite(const openbof::SpriteDraw& sprite);
};

struct NineSliceTextures {
    u64 corner_tl = 0u;
    u64 corner_tr = 0u;
    u64 corner_bl = 0u;
    u64 corner_br = 0u;
    u64 edge_top = 0u;
    u64 edge_bottom = 0u;
    u64 edge_left = 0u;
    u64 edge_right = 0u;
    u64 window_swatch = 0u;
    u64 backdrop = 0u;
    u64 cursor = 0u;
    u64 page_cursor = 0u;

    [[nodiscard]] constexpr bool HasAllSlices() const noexcept {
        return corner_tl != 0u && corner_tr != 0u && corner_bl != 0u && corner_br != 0u && edge_top != 0u &&
               edge_bottom != 0u && edge_left != 0u && edge_right != 0u;
    }

    [[nodiscard]] constexpr bool HasCursor() const noexcept { return cursor != 0u; }
    [[nodiscard]] constexpr bool HasPageCursor() const noexcept { return page_cursor != 0u || cursor != 0u; }
};

[[nodiscard]] WindowSkin SkinFromIndex(u8 skin_index, u8 backdrop = 0u) noexcept;
[[nodiscard]] SkinPalette LookupSkinPalette(WindowSkin skin) noexcept;
[[nodiscard]] cstr WindowPaletteName(u8 palette) noexcept;
[[nodiscard]] cstr WindowFrameModeName(WindowFrameMode mode) noexcept;
[[nodiscard]] cstr WindowBackdropName(u8 backdrop) noexcept;

} // namespace bof3::ui
