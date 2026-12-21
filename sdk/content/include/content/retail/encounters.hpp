#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct Encounter {
    std::array<std::uint8_t, 8> enemies;
    std::uint8_t rate;
};

struct EnemyItem {
    std::uint8_t index, category, rate, flags;
};

struct EnemyAction {
    std::uint8_t condition;
    std::array<std::uint8_t, 7> parameters;
    std::array<std::uint8_t, 8> skills;
};

struct Enemy {
    std::array<std::uint8_t, 8> name;
    std::uint16_t id;
    std::uint8_t choice_ai;
    std::array<std::uint8_t, 3> unknown_0b;
    std::uint8_t target, unknown_0f;
    std::uint16_t zenny, experience;
    std::uint8_t level;
    std::array<std::uint8_t, 3> unknown_15;
    std::array<std::uint8_t, 8> initial_skills;
    std::uint16_t hp, ap, power, defense, agility, intellect;
    EnemyItem steal, drop;
    std::array<EnemyAction, 4> actions;
    std::array<std::uint8_t, 4> unknown_74;
    std::array<std::uint8_t, 9> resistances;
    std::array<std::uint8_t, 7> unknown_81;
};

struct EncounterBlock {
    const std::array<Encounter, 8> encounters;
    const std::array<Enemy, 8> enemies;
    const std::vector<std::byte> tail;
};

EncounterBlock parse_encounters(std::span<const std::byte> bytes);
std::vector<std::byte> encode_encounters(const EncounterBlock& block);

} // namespace content::retail
