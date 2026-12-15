#pragma once

#include <bof3/ui_art.hpp>
#include <engine/core/types.hpp>
#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {
using namespace engine::types;

enum class StartResult : u8 {
    Active = 0,
    NewGame,
    LoadGame,
    BackToTitle,
};

// Retail Start menu overlay over the dimmed title artwork (New Game / Load Game).
class StartScreen {
public:
    void reset() noexcept { selection_ = 0u; }
    [[nodiscard]] StartResult tick(u32 repeated, u32 pressed) noexcept;
    void render(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] u32 selection() const noexcept { return selection_; }

private:
    u32 selection_ = 0u;
};

} // namespace bof3
