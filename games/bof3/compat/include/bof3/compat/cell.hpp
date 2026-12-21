#pragma once

#include <bof3/types.hpp>

#include <cstdint>

namespace bof3::compat {

// Area_CellIsBlocked (0x801a20f8). The low nibble selects a variant.
// Height checks, directional steps and scripted effects are separate.
constexpr bool cell_is_blocked(u8 code) noexcept {
    const auto type = code & 0xf0u;
    return (type >= 0x10 && type <= 0x50) || type == 0xa0 || type == 0xb0 || type == 0xf0;
}

// func_801BB2B8 (party_field_walk.c): split-layer cells (0x20..0x2F) admit the
// player unless stepping directly between even (0x20) and odd (0x21) layers.
constexpr bool player_split_layer_passable(u8 from_code, u8 to_code) noexcept {
    if ((to_code & 0xf0u) != 0x20u) return false;
    return (from_code & 0xf0u) != 0x20u || (from_code & 0xf1u) == (to_code & 0xf1u);
}

// Party_IsLedgeFacingMatch (party_field_walk.c): directional climbable ladder cells (0xB0..0xBF).
// Low nibble 0..5 matches exact facing; 8 accepts FACING_RIGHT (3) or FACING_DOWN (5).
constexpr bool ladder_accepts_facing(u8 code, u8 facing) noexcept {
    if ((code & 0xf0u) != 0xb0u) return false;
    const auto dir = static_cast<u8>(code & 0x0fu);
    if (dir < 6u) return dir == facing;
    if (dir == 8u) return facing == 3u || facing == 5u;
    return false;
}

// Opposite facing climbs back up a directional ladder from the lower landing.
constexpr bool ladder_accepts_climb_up(u8 code, u8 facing) noexcept {
    return ladder_accepts_facing(code, static_cast<u8>(facing ^ 4u));
}

} // namespace bof3::compat
