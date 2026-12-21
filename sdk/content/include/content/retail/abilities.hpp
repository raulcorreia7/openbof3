#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct Ability {
    std::array<std::byte, 12> name;
    u8 flags, type, cost, power, elements, ability_flags;
    std::array<std::byte, 2> reserved;
};

struct AbilityTable {
    const std::vector<Ability> rows;
    const std::vector<std::byte> prefix, suffix;
};

AbilityTable parse_abilities(std::span<const std::byte> payload, usize offset = 0x3570c - 0x800, usize count = 228);
std::vector<std::byte> encode_abilities(const AbilityTable& table);

} // namespace content::retail
