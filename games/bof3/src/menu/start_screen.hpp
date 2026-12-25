#pragma once

#include <bof3/schema/ui_art.hpp>
#include <engine/core/math.hpp>
#include <openbof/sdk/host_bridge.hpp>

namespace bof3 {
using namespace core;

enum class StartResult : u8 {
    Active = 0,
    NewGame,
    LoadGame,
    BackToTitle,
};

// Retail Start menu overlay over the dimmed title artwork (New Game / Load Game).
class StartScreen {
public:
    void Reset() noexcept { m_selection = 0u; }
    [[nodiscard]] StartResult Tick(u32 repeated, u32 pressed) noexcept;
    void Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] u32 Selection() const noexcept { return m_selection; }

private:
    u32 m_selection = 0u;
};

} // namespace bof3
