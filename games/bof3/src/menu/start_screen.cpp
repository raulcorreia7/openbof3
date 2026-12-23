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
constexpr f32 kNumeralX = 26.0f;
constexpr f32 kNumeralY = 24.0f;
constexpr f32 kNumeralWidth = 288.0f;
constexpr f32 kNumeralHeight = 160.0f;
constexpr f32 kWordmarkX = -6.0f;
constexpr f32 kWordmarkY = 28.0f;
constexpr f32 kWordmarkWidth = 320.0f;
constexpr f32 kWordmarkHeight = 128.0f;
constexpr f32 kNewGameX = 96.0f;
constexpr f32 kNewGameWidth = 128.0f;
constexpr f32 kLoadGameX = 92.0f;
constexpr f32 kLoadGameWidth = 144.0f;
constexpr f32 kOptionHeight = 16.0f;

} // namespace

StartResult StartScreen::Tick(u32 repeated, u32 pressed) noexcept {
    if ((repeated & (sim::HostInputUp | sim::HostInputDown)) != 0u) {
        m_selection ^= 1u;
    }
    if ((pressed & sim::HostInputCancel) != 0u) {
        return StartResult::BackToTitle;
    }
    if ((pressed & (sim::HostInputConfirm | sim::HostInputMenu)) != 0u) {
        return m_selection == 0u ? StartResult::NewGame : StartResult::LoadGame;
    }
    return StartResult::Active;
}

void StartScreen::Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(ratio);

    constexpr Vec4 kDim{kDimAlpha, kDimAlpha, kDimAlpha, 1.0f};
    DrawTintedArt(frame, art, UIArt::Numeral, c.X(kNumeralX), c.Y(kNumeralY), c.W(kNumeralWidth), c.H(kNumeralHeight),
                  kDim, kNumeralLayer);
    DrawTintedArt(frame, art, UIArt::Wordmark, c.X(kWordmarkX), c.Y(kWordmarkY), c.W(kWordmarkWidth),
                  c.H(kWordmarkHeight), kDim, kWordmarkLayer);

    const Vec4 active_tint{1.0f, 1.0f, 1.0f, 1.0f};
    const Vec4 idle_tint{kIdleAlpha, kIdleAlpha, kIdleAlpha, 1.0f};
    DrawTintedArt(frame, art, UIArt::NewGame, c.X(kNewGameX), c.Y(kNewGameY), c.W(kNewGameWidth), c.H(kOptionHeight),
                  m_selection == 0u ? active_tint : idle_tint, kOptionLayer);
    DrawTintedArt(frame, art, UIArt::LoadGame, c.X(kLoadGameX), c.Y(kLoadGameY), c.W(kLoadGameWidth),
                  c.H(kOptionHeight), m_selection == 1u ? active_tint : idle_tint, kOptionLayer);

    const f32 cursor_y = m_selection == 0u ? kNewGameY : kLoadGameY;
    DrawCursorArt(frame, art, ratio, c.X(kCursorX), c.Y(cursor_y + kCursorYOffset), c.H(kCursorHeight), kCursorLayer);
}

} // namespace bof3
