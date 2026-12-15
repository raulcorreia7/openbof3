#pragma once

#include <bof3/ui_art.hpp>
#include <engine/core/types.hpp>
#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {
using namespace engine::types;

enum class TitleState : u8 {
    Begin = 0,
    WaitFade,
    AdvanceFade,
    WaitStart,
    FadeOut,
    Leave,
};

enum class TitleResult : u8 {
    Active = 0,
    OpenStartMenu,
    StartAttract,
};

// Retail Title_Update sequence: mural pan -> fade to black -> logo settle -> pulsing PRESS START -> fade out.
class TitleScreen {
public:
    void reset() noexcept;
    [[nodiscard]] TitleResult tick(u32 pressed) noexcept;
    void render(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] TitleState state() const noexcept { return state_; }
    [[nodiscard]] u32 frame_counter() const noexcept { return counter_; }

private:
    TitleState state_ = TitleState::Begin;
    u32 counter_ = 0u;
    u32 state_timer_ = 0u;
    f32 mural_scroll_ = 200.0f;
    f32 mural_alpha_ = 0.0f;
    f32 primary_alpha_ = 0.0f;
    f32 secondary_alpha_ = 0.0f;
    f32 fade_alpha_ = 0.0f;
};

} // namespace bof3
