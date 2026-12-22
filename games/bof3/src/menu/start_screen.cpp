#include "menu/start_screen.hpp"

#include "ui/canvas.hpp"

namespace bof3 {

namespace {

constexpr f32 kDimAlpha = 0.42f;
constexpr f32 kIdleAlpha = 0.45f;
constexpr u32 kNumeralLayer = 6u;
constexpr u32 kWordmarkLayer = 7u;
constexpr u32 kOptionLayer = 12u;
constexpr u32 kCursorLayer = 16u;
constexpr f32 kNewGameY = 80.0f;
constexpr f32 kLoadGameY = 112.0f;
constexpr f32 kCursorX = 66.0f;
constexpr f32 kCursorYOffset = 2.0f;
constexpr f32 kCursorHeight = 12.0f;

} // namespace

StartResult StartScreen::tick(u32 repeated, u32 pressed) noexcept {
    if ((repeated & (sim::HostInputUp | sim::HostInputDown)) != 0u) {
        selection_ ^= 1u;
    }
    if ((pressed & sim::HostInputCancel) != 0u) {
        return StartResult::BackToTitle;
    }
    if ((pressed & (sim::HostInputConfirm | sim::HostInputMenu)) != 0u) {
        return selection_ == 0u ? StartResult::NewGame : StartResult::LoadGame;
    }
    return StartResult::Active;
}

void StartScreen::render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(ratio);

    constexpr Vec4 dim{kDimAlpha, kDimAlpha, kDimAlpha, 1.0f};
    draw_tinted_art(frame, art, UIArt::Numeral, c.x(26.0f), c.y(24.0f), c.w(288.0f), c.h(160.0f), dim, kNumeralLayer);
    draw_tinted_art(frame, art, UIArt::Wordmark, c.x(-6.0f), c.y(28.0f), c.w(320.0f), c.h(128.0f), dim, kWordmarkLayer);

    const Vec4 active_tint{1.0f, 1.0f, 1.0f, 1.0f};
    const Vec4 idle_tint{kIdleAlpha, kIdleAlpha, kIdleAlpha, 1.0f};
    draw_tinted_art(frame, art, UIArt::NewGame, c.x(96.0f), c.y(kNewGameY), c.w(128.0f), c.h(16.0f),
                    selection_ == 0u ? active_tint : idle_tint, kOptionLayer);
    draw_tinted_art(frame, art, UIArt::LoadGame, c.x(92.0f), c.y(kLoadGameY), c.w(144.0f), c.h(16.0f),
                    selection_ == 1u ? active_tint : idle_tint, kOptionLayer);

    const f32 cursor_y = selection_ == 0u ? kNewGameY : kLoadGameY;
    draw_cursor_art(frame, art, ratio, c.x(kCursorX), c.y(cursor_y + kCursorYOffset), c.h(kCursorHeight), kCursorLayer);
}

} // namespace bof3
