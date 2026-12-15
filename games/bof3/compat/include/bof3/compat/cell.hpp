#pragma once

#include <cstdint>

namespace bof3::compat {

// Area_CellIsBlocked (0x801a20f8). The low nibble selects a variant.
// Height checks, directional steps and scripted effects are separate.
constexpr bool cell_is_blocked(std::uint8_t code) noexcept {
    const auto type = code & 0xf0u;
    return (type >= 0x10 && type <= 0x50) || type == 0xa0 || type == 0xb0 || type == 0xf0;
}

} // namespace bof3::compat
