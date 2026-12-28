#pragma once

#include <engine/core/scalars.hpp>

namespace bof3 {

using ::core::f32;
using ::core::u16;
// Ordering of decoded retail UI artwork shared between the retail importer and the game module.
enum class UIArt : u16 {
    Mural = 0,
    Numeral = 1,
    Wordmark = 2,
    Copyright = 3,
    NewGame = 4,
    LoadGame = 5,
    Cursor = 6,
    Window = 7,
    Latin = 8,
    Portraits = 9,
    FishCards = Portraits + 7,
    Fish = FishCards + 23,
    Lures = Fish + 23 * 4,
    Angler = Lures + 18 * 4,
    Fairies = Angler + 7,
    Chef = Fairies + 7 * 6,
    Shisu = Chef + 1,
    Cards = Shisu + 3,
    Jobs = Cards + 10,
    Commands = Jobs + 13,
    Night = Commands + 14,
    Dunes = Night + 1,
    Traveler = Dunes + 1,
    Well = Traveler + 6,
    FrameCorners = Well + 5,
    FrameEdges = FrameCorners + 4,
    MenuBackdrop = FrameEdges + 4,
    Icons8 = MenuBackdrop + 4,
    StyleColors = Icons8 + 16,
    PressStart = StyleColors + 1,
    Trademark = PressStart + 1,
    CopyrightLine2 = Trademark + 1,
    Count = CopyrightLine2 + 1,
};

// Centered 4:3 virtual viewport canvas mapped into normalized [0, 1] viewport space.
inline constexpr f32 kVirtualCanvasWidthPx = 320.0f;
inline constexpr f32 kVirtualCanvasHeightPx = 240.0f;
inline constexpr f32 kMinViewportAspectRatio = 0.25f;
inline constexpr f32 kDefaultViewportAspectRatio = 4.0f / 3.0f;
inline constexpr f32 kInvDefaultViewportAspectRatio = 3.0f / 4.0f;

struct ViewportCanvas {
    f32 origin_x = 0.0f;
    f32 origin_y = 0.0f;
    f32 width = 1.0f;
    f32 height = 1.0f;
    f32 logical_width = kVirtualCanvasWidthPx;
    f32 logical_height = kVirtualCanvasHeightPx;

    [[nodiscard]] constexpr f32 X(f32 px) const noexcept { return origin_x + (px / logical_width) * width; }
    [[nodiscard]] constexpr f32 Y(f32 py) const noexcept { return origin_y + (py / logical_height) * height; }
    [[nodiscard]] constexpr f32 W(f32 pw) const noexcept { return (pw / logical_width) * width; }
    [[nodiscard]] constexpr f32 H(f32 ph) const noexcept { return (ph / logical_height) * height; }
    [[nodiscard]] constexpr f32 CenterX() const noexcept { return logical_width * 0.5f; }
    [[nodiscard]] constexpr f32 CenterY() const noexcept { return logical_height * 0.5f; }
    [[nodiscard]] constexpr f32 VisibleMinX() const noexcept {
        return width > 0.0f ? (-origin_x / width) * logical_width : 0.0f;
    }
    [[nodiscard]] constexpr f32 VisibleMaxX() const noexcept {
        return width > 0.0f ? ((1.0f - origin_x) / width) * logical_width : logical_width;
    }
};

[[nodiscard]] inline ViewportCanvas MakeViewportCanvas(f32 ratio) noexcept {
    const f32 safe = ratio > kMinViewportAspectRatio ? ratio : kMinViewportAspectRatio;
    const f32 width = kDefaultViewportAspectRatio / safe < 1.0f ? kDefaultViewportAspectRatio / safe : 1.0f;
    const f32 height = width * safe * kInvDefaultViewportAspectRatio;
    return {(1.0f - width) * 0.5f, (1.0f - height) * 0.5f, width, height,
            kVirtualCanvasWidthPx, kVirtualCanvasHeightPx};
}

} // namespace bof3
