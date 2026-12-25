#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u8;
using ::core::usize;
inline constexpr usize kAbilityNameBytes = 12;
inline constexpr usize kUsaAbilitiesPayloadOffset = 0x3570c - 0x800;
inline constexpr usize kUsaAbilitiesCount = 228;

struct Ability {
    std::array<std::byte, kAbilityNameBytes> name;
    u8 flags, type, cost, power, elements, ability_flags;
    std::array<std::byte, 2> reserved;
};

struct AbilityTable {
    const std::vector<Ability> rows;
    const std::vector<std::byte> prefix, suffix;
};

AbilityTable ParseAbilities(std::span<const std::byte> payload, usize offset = kUsaAbilitiesPayloadOffset,
                            usize count = kUsaAbilitiesCount);
std::vector<std::byte> EncodeAbilities(const AbilityTable& table);

} // namespace bof3::assets::formats
