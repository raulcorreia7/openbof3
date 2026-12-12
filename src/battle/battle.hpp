#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace reborn {
enum class CombatantId : std::uint32_t {};
enum class AbilityId : std::uint32_t {};
enum class Side { Party, Enemy };
enum class Priority { Normal = 0, Item = 1, Quick = 2, First = 4 };
enum class Effect { Strike, Damage, Heal, Poison };

struct AbilityDefinition {
	Effect effect;
	Priority priority = Priority::Normal;
	std::uint16_t power = 0;
};

struct CombatantDefinition {
	CombatantId id;
	Side side;
	std::uint16_t max_hp, level, agility, intelligence;
	std::uint16_t power = 0, defense = 0, accuracy = 100;
	std::int16_t damage_percent = 100, heal_percent = 100, status_percent = 100;
	std::uint16_t evasion = 0;
	bool guarded = false, immune = false, disabled = false, preemptive = false;
};

struct BattleRules {
	// Slot order within each side breaks ties and determines enemy draws.
	std::vector<CombatantDefinition> slots;
	std::map<AbilityId, AbilityDefinition> abilities;
	// Each row starts at the given level, including the first row at zero.
	std::map<unsigned, int> priority_percent;
	std::map<unsigned, std::array<std::int16_t, 16>> enemy_bonus;
	std::array<std::uint16_t, 8> spell_percent;
	std::array<std::uint16_t, 8> melee_scale;
	std::uint16_t enemy_level_divisor = 0;
	bool defensive_formation = false;
};

struct CombatantState {
	std::uint16_t hp;
	bool poisoned = false;
	bool operator==(const CombatantState&) const = default;
};

struct BattleState {
	std::uint32_t seed;
	std::map<CombatantId, CombatantState> members;
	bool operator==(const BattleState&) const = default;
};

struct BattleCommand {
	CombatantId actor;
	AbilityId ability;
	std::vector<CombatantId> targets;
	bool critical = false;
};

struct ActionResult {
	CombatantId target;
	int hp_delta;
	bool hit;
	bool added_poison;
	bool operator==(const ActionResult&) const = default;
};

bool valid(const BattleRules&, const BattleState&);
std::optional<std::vector<CombatantId>> turn_order(const BattleRules&, BattleState&,
	const std::map<CombatantId, AbilityId>& choices, bool preemptive = false);
std::optional<std::vector<ActionResult>> resolve(const BattleRules&, BattleState&, const BattleCommand&);
}
