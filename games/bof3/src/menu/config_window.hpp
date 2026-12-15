#pragma once

#include <bof3/ui_art.hpp>
#include <engine/core/types.hpp>
#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {
using namespace engine::types;

// Retail Menu_ConfigChooseOption settings persisted across reloads and saves.
struct GameOptions {
    u8 message_speed = 1u; // 0: Slow, 1: Normal, 2: Fast
    u8 window_style = 0u;  // 0..3 retail window palette
    u8 window_clut = 0u;   // 0..3 retail tapestry backdrop strip
    bool mono_sound = false;
    bool autorun = false;
    u8 controller_preset = 0u; // 0: Type A, 1: Type B
};

enum class ConfigResult : u8 {
    Active = 0,
    Confirmed,
    Cancelled,
};

// Retail ConfigWindow shown after New Game name entry and from Camp -> Config.
class ConfigWindow {
public:
    static constexpr u32 kRowCount = 7u;

    void reset() noexcept { row_ = 0u; }
    [[nodiscard]] ConfigResult tick(u32 repeated, u32 pressed, GameOptions& options) noexcept;
    void render(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 ratio,
                const GameOptions& options) const;

    [[nodiscard]] u32 selected_row() const noexcept { return row_; }

private:
    u32 row_ = 0u;
};

} // namespace bof3
