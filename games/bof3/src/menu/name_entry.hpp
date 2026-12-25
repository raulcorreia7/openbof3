#pragma once

#include <bof3/schema/ui_art.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <openbof/sdk/host_bridge.hpp>

namespace bof3 {
using namespace core;
using core::Str;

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

    void Reset(Str initial_name = "Ryu");
    [[nodiscard]] NameEntryResult Tick(u32 repeated, u32 pressed, Str& hero_name);
    void Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] const Str& Draft() const noexcept { return m_draft; }
    [[nodiscard]] u32 CursorCol() const noexcept { return m_col; }
    [[nodiscard]] u32 CursorRow() const noexcept { return m_row; }

private:
    Str m_draft{"Ryu"};
    u32 m_col = 0u;
    u32 m_row = 0u;
    bool m_replace = true;
};

} // namespace bof3
