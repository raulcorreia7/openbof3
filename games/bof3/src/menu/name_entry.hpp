#pragma once

#include <bof3/ui_art.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {
using namespace engine::types;
using engine::core::Str;

enum class NameEntryResult : u8 {
    Active = 0,
    Confirmed,
    Cancelled,
};

// Retail 7x12 New Game character naming screen (5+5+2 glyph split + Next/Back/Quit/Start wide actions).
class NameEntry {
public:
    static constexpr u32 kColumns = 12u;
    static constexpr u32 kRows = 7u;

    void reset(Str initial_name = "Ryu");
    [[nodiscard]] NameEntryResult tick(u32 repeated, u32 pressed, Str& hero_name);
    void render(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] const Str& draft() const noexcept { return draft_; }
    [[nodiscard]] u32 cursor_col() const noexcept { return col_; }
    [[nodiscard]] u32 cursor_row() const noexcept { return row_; }

private:
    Str draft_{"Ryu"};
    u32 col_ = 0u;
    u32 row_ = 0u;
    bool replace_ = true;
};

} // namespace bof3
