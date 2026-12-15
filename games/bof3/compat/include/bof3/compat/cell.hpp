#pragma once

#include <cstdint>

namespace bof3::compat {

// Area_CellIsBlocked (0x801a20f8). The low nibble selects a variant.
// Height checks, directional steps and scripted effects are separate.
constexpr bool cell_is_blocked(std::uint8_t code) noexcept {
    const auto type = code & 0xf0u;
    return (type >= 0x10 && type <= 0x50) || type == 0xa0 || type == 0xb0 || type == 0xf0;
}

// func_801BB2B8 (party_field_walk.c): split-layer cells (0x20..0x2F) admit the
// player unless stepping directly between even (0x20) and odd (0x21) layers.
constexpr bool player_split_layer_passable(std::uint8_t from_code, std::uint8_t to_code) noexcept {
    if ((to_code & 0xf0u) != 0x20u) return false;
    return (from_code & 0xf0u) != 0x20u || (from_code & 0xf1u) == (to_code & 0xf1u);
}

} // namespace bof3::compat
