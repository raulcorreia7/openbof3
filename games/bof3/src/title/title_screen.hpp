#pragma once

#include <bof3/schema/ui_art.hpp>
#include <engine/core/math.hpp>
#include <openbof/sdk/host_bridge.hpp>

namespace bof3 {
using namespace core;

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
    void Reset() noexcept;
    [[nodiscard]] TitleResult Tick(u32 pressed) noexcept;
    void Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] TitleState State() const noexcept { return m_state; }
    [[nodiscard]] u32 FrameCounter() const noexcept { return m_counter; }

private:
    static constexpr f32 kInitialMuralScroll = 200.0f;

    TitleState m_state = TitleState::Begin;
    u32 m_counter = 0u;
    u32 m_state_timer = 0u;
    f32 m_mural_scroll = kInitialMuralScroll;
    f32 m_mural_alpha = 0.0f;
    f32 m_primary_alpha = 0.0f;
    f32 m_secondary_alpha = 0.0f;
    f32 m_fade_alpha = 0.0f;
};

} // namespace bof3
