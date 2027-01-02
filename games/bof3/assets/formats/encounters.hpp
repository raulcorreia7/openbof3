#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u8;
using ::core::usize;
inline constexpr usize kEncounterEnemySlots = 8;
inline constexpr usize kEnemyActionParamBytes = 7;
inline constexpr usize kEnemyActionSkillSlots = 8;
inline constexpr usize kEnemyNameBytes = 8;
inline constexpr usize kEnemyUnknown0bBytes = 3;
inline constexpr usize kEnemyUnknown15Bytes = 3;
inline constexpr usize kEnemyInitialSkillSlots = 8;
inline constexpr usize kEnemyActionCount = 4;
inline constexpr usize kEnemyUnknown74Bytes = 4;
inline constexpr usize kEnemyResistanceCount = 9;
inline constexpr usize kEnemyUnknown81Bytes = 7;

struct Encounter {
    std::array<u8, kEncounterEnemySlots> enemies;
    u8 rate;
};

struct EnemyItem {
    u8 index, category, rate, flags;

    [[nodiscard]] constexpr bool ValidFor(std::span<const usize> category_sizes) const noexcept {
        constexpr u8 kMaxDropRate = 7u;
        return category < category_sizes.size() && index < category_sizes[category] && rate <= kMaxDropRate;
    }
};

struct EnemyAction {
    u8 condition;
    std::array<u8, kEnemyActionParamBytes> parameters;
    std::array<u8, kEnemyActionSkillSlots> skills;
};

struct Enemy {
    std::array<u8, kEnemyNameBytes> name;
    u16 id;
    u8 choice_ai;
    std::array<u8, kEnemyUnknown0bBytes> unknown_0b;
    u8 target, unknown_0f;
    u16 zenny, experience;
    u8 level;
    std::array<u8, kEnemyUnknown15Bytes> unknown_15;
    std::array<u8, kEnemyInitialSkillSlots> initial_skills;
    u16 hp, ap, power, defense, agility, intellect;
    EnemyItem steal, drop;
    std::array<EnemyAction, kEnemyActionCount> actions;
    std::array<u8, kEnemyUnknown74Bytes> unknown_74;
    std::array<u8, kEnemyResistanceCount> resistances;
    std::array<u8, kEnemyUnknown81Bytes> unknown_81;
};

struct EncounterBlock {
    const std::array<Encounter, 8> encounters;
    const std::array<Enemy, 8> enemies;
    const std::vector<std::byte> tail;
};

EncounterBlock ParseEncounters(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeEncounters(const EncounterBlock& block);

} // namespace bof3::assets::formats
