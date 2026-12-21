#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct Ability {
    std::array<std::byte, 12> name;
    std::uint8_t flags, type, cost, power, elements, ability_flags;
    std::array<std::byte, 2> reserved;
};

struct AbilityTable {
    const std::vector<Ability> rows;
    const std::vector<std::byte> prefix, suffix;
};

AbilityTable parse_abilities(std::span<const std::byte> payload, std::size_t offset = 0x3570c - 0x800,
                             std::size_t count = 228);
std::vector<std::byte> encode_abilities(const AbilityTable& table);

} // namespace content::retail
