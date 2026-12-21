#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct Encounter {
    std::array<u8, 8> enemies;
    u8 rate;
};

struct EnemyItem {
    u8 index, category, rate, flags;
};

struct EnemyAction {
    u8 condition;
    std::array<u8, 7> parameters;
    std::array<u8, 8> skills;
};

struct Enemy {
    std::array<u8, 8> name;
    u16 id;
    u8 choice_ai;
    std::array<u8, 3> unknown_0b;
    u8 target, unknown_0f;
    u16 zenny, experience;
    u8 level;
    std::array<u8, 3> unknown_15;
    std::array<u8, 8> initial_skills;
    u16 hp, ap, power, defense, agility, intellect;
    EnemyItem steal, drop;
    std::array<EnemyAction, 4> actions;
    std::array<u8, 4> unknown_74;
    std::array<u8, 9> resistances;
    std::array<u8, 7> unknown_81;
};

struct EncounterBlock {
    const std::array<Encounter, 8> encounters;
    const std::array<Enemy, 8> enemies;
    const std::vector<std::byte> tail;
};

EncounterBlock parse_encounters(std::span<const std::byte> bytes);
std::vector<std::byte> encode_encounters(const EncounterBlock& block);

} // namespace content::retail
