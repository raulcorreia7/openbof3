#pragma once

#include <engine/core/types.hpp>

namespace bof3 {

using namespace engine::types;

// Ordering of decoded retail UI artwork shared between the legacy adapter and the game module.
enum class UiArt : u16 {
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

// Centered 320x240 retail PlayStation virtual canvas mapped into normalized [0, 1] viewport space.
struct PsxCanvas {
    f32 origin_x = 0.0f;
    f32 origin_y = 0.0f;
    f32 width = 1.0f;
    f32 height = 1.0f;

    [[nodiscard]] constexpr f32 x(f32 px) const noexcept { return origin_x + (px / 320.0f) * width; }
    [[nodiscard]] constexpr f32 y(f32 py) const noexcept { return origin_y + (py / 240.0f) * height; }
    [[nodiscard]] constexpr f32 w(f32 pw) const noexcept { return (pw / 320.0f) * width; }
    [[nodiscard]] constexpr f32 h(f32 ph) const noexcept { return (ph / 240.0f) * height; }
};

[[nodiscard]] inline PsxCanvas make_psx_canvas(f32 ratio) noexcept {
    const f32 safe = ratio > 0.25f ? ratio : 0.25f;
    const f32 width = (4.0f / 3.0f) / safe < 1.0f ? (4.0f / 3.0f) / safe : 1.0f;
    const f32 height = width * safe * (3.0f / 4.0f);
    return {(1.0f - width) * 0.5f, (1.0f - height) * 0.5f, width, height};
}

} // namespace bof3
