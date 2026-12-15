#include "menu/start_screen.hpp"

#include "ui/canvas.hpp"

namespace bof3 {

StartResult StartScreen::tick(u32 repeated, u32 pressed) noexcept {
    if ((repeated & (engine::sim::HostInputUp | engine::sim::HostInputDown)) != 0u) {
        selection_ ^= 1u;
    }
    if ((pressed & engine::sim::HostInputCancel) != 0u) {
        return StartResult::BackToTitle;
    }
    if ((pressed & (engine::sim::HostInputConfirm | engine::sim::HostInputMenu)) != 0u) {
        return selection_ == 0u ? StartResult::NewGame : StartResult::LoadGame;
    }
    return StartResult::Active;
}

void StartScreen::render(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art,
                         f32 ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const PsxCanvas c = make_psx_canvas(ratio);

    constexpr Vec4 dim{0.42f, 0.42f, 0.42f, 1.0f};
    draw_tinted_art(frame, art, UiArt::Numeral, c.x(26.0f), c.y(24.0f), c.w(288.0f), c.h(160.0f), dim, 6u);
    draw_tinted_art(frame, art, UiArt::Wordmark, c.x(-6.0f), c.y(28.0f), c.w(320.0f), c.h(128.0f), dim, 7u);

    const Vec4 active_tint{1.0f, 1.0f, 1.0f, 1.0f};
    const Vec4 idle_tint{0.45f, 0.45f, 0.45f, 1.0f};
    draw_tinted_art(frame, art, UiArt::NewGame, c.x(96.0f), c.y(80.0f), c.w(128.0f), c.h(16.0f),
                    selection_ == 0u ? active_tint : idle_tint, 12u);
    draw_tinted_art(frame, art, UiArt::LoadGame, c.x(92.0f), c.y(112.0f), c.w(144.0f), c.h(16.0f),
                    selection_ == 1u ? active_tint : idle_tint, 12u);

    const f32 cursor_y = selection_ == 0u ? 80.0f : 112.0f;
    draw_cursor_art(frame, art, ratio, c.x(66.0f), c.y(cursor_y + 2.0f), c.h(12.0f), 16u);
}

} // namespace bof3
