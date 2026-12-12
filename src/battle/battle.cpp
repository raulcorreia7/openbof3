#include "battle/battle.hpp"

#include <algorithm>
#include <iterator>
#include <set>

namespace reborn {
namespace {
unsigned draw(BattleState& battle) {
	battle.seed = battle.seed * 1103515245u + 12345u;
	return (battle.seed >> 16) & 32767u;
}

const CombatantDefinition* find(const BattleRules& rules, CombatantId id) {
	for (const auto& member : rules.slots) {
		if (member.id == id) return &member;
	}
	return nullptr;
}

std::int64_t spell(const BattleRules& rules, BattleState& state, const CombatantDefinition& target,
                   std::int64_t base) {
	const int resistance = std::max(50, 100 - target.intelligence / 5);
	const auto scaled = base * resistance / 100 * target.damage_percent / 100;
	auto amount = scaled * rules.spell_percent[draw(state) & 7] / 10000;
	if (rules.defensive_formation && target.side == Side::Party && amount > 0) amount -= amount / 4;
	if (target.guarded) amount /= 2;
	return target.immune ? 0 : amount;
}

int party_defense(const BattleRules& rules, const CombatantDefinition& target) {
	std::int64_t total = 0, count = 0;
	for (const auto& member : rules.slots) {
		if (member.side != Side::Party) continue;
		total += member.defense;
		++count;
	}
	return (total / count + target.defense) / 2;
}

int strike(const BattleRules& rules, BattleState& state, const CombatantDefinition& actor,
           const CombatantDefinition& target, bool critical, bool& hit) {
	const bool enemy = actor.side == Side::Enemy;
	auto roll = [&](int defense) {
		int power = std::max(0, actor.power - defense);
		if (enemy) power += actor.level * (2 + draw(state) % 2) / rules.enemy_level_divisor;
		power += draw(state) & 1;
		const auto scale = rules.melee_scale[draw(state) & 7];
		const auto fixed = std::int64_t(power) * 205 * scale / 256 * target.damage_percent / 100;
		return (fixed + 128) >> 8;
	};

	auto amount = roll(enemy ? party_defense(rules, target) : target.defense);
	if (critical) {
		amount = amount * 2 + roll(0) / 4;
	} else {
		const auto accuracy_roll = draw(state) % 100;
		hit = enemy ? accuracy_roll > target.evasion : accuracy_roll < actor.accuracy;
		if (!hit) return 0;
	}
	if (enemy && rules.defensive_formation) amount -= amount >> 2;
	if (state.members.at(target.id).poisoned) amount -= amount >> 2;
	if (critical && amount == 0) amount = 1;
	return target.immune ? 0 : std::clamp<std::int64_t>(amount, -9999, 9999);
}

ActionResult apply(const BattleRules& rules, BattleState& state, const CombatantDefinition& actor,
                   const CombatantDefinition& target, AbilityDefinition ability, bool critical) {
	auto& member = state.members.at(target.id);
	const auto base = std::int64_t(ability.power) * (100 + actor.intelligence);
	std::int64_t damage = 0;
	ActionResult result{target.id, 0, true, false};
	switch (ability.effect) {
	case Effect::Strike:
		damage = strike(rules, state, actor, target, critical, result.hit);
		break;
	case Effect::Damage:
		damage = spell(rules, state, target, base);
		break;
	case Effect::Heal:
		damage = -(base * target.heal_percent / 10000);
		break;
	case Effect::Poison: {
		const int threshold = std::min(100, 50 + actor.intelligence / 5);
		const int rate = std::max(50, 125 - target.intelligence / 5);
		const int chance = threshold * rate * target.status_percent / 10000;
		result.hit = target.status_percent == -1 || int(draw(state) % 100) < chance;
		result.added_poison = result.hit && !member.poisoned;
		member.poisoned |= result.hit;
		break;
	}
	}
	const int next = std::clamp<std::int64_t>(member.hp - damage, 0, target.max_hp);
	result.hp_delta = next - member.hp;
	member.hp = next;
	return result;
}
}

bool valid(const BattleRules& rules, const BattleState& state) {
	if (rules.slots.empty() || rules.slots.size() != state.members.size()) return false;
	std::set<CombatantId> seen;
	for (const auto& slot : rules.slots) {
		if (slot.id == CombatantId{} || !seen.insert(slot.id).second || !slot.max_hp ||
		    !state.members.contains(slot.id) || state.members.at(slot.id).hp > slot.max_hp) return false;
	}
	return true;
}

std::optional<std::vector<CombatantId>> turn_order(const BattleRules& rules, BattleState& state,
	const std::map<CombatantId, AbilityId>& choices, bool preemptive) {
	if (!valid(rules, state) || !rules.priority_percent.contains(0) ||
	    !rules.enemy_bonus.contains(0)) return std::nullopt;
	for (auto [id, skill] : choices) {
		if (!state.members.contains(id) || !rules.abilities.contains(skill)) return std::nullopt;
	}

	struct Rank { CombatantId id; Side side; std::int64_t score; };
	std::vector<Rank> ranks;
	for (const auto& slot : rules.slots) {
		if (!state.members.at(slot.id).hp || slot.disabled || (preemptive && !slot.preemptive)) continue;
		std::int64_t bonus = 0;
		if (slot.side == Side::Enemy) {
			const auto& row = std::prev(rules.enemy_bonus.upper_bound(slot.level))->second;
			bonus = row[draw(state) & 15];
		} else if (choices.contains(slot.id)) {
			const auto priority = rules.abilities.at(choices.at(slot.id)).priority;
			const auto scale = std::prev(rules.priority_percent.upper_bound(slot.level))->second;
			bonus = std::int64_t(priority) * scale / 100;
		}
		ranks.push_back({slot.id, slot.side, slot.agility + bonus});
	}
	std::stable_partition(ranks.begin(), ranks.end(), [](Rank rank) {
		return rank.side == Side::Party;
	});

	// A later faster slot can reverse two earlier ties through an exchange.
	std::vector<CombatantId> order;
	for (auto i = ranks.begin(); i != ranks.end(); ++i) {
		for (auto j = i + 1; j != ranks.end(); ++j) {
			if (j->score > i->score) std::iter_swap(i, j);
		}
		order.push_back(i->id);
	}
	return order;
}

std::optional<std::vector<ActionResult>> resolve(const BattleRules& rules, BattleState& state,
                                                  const BattleCommand& command) {
	if (!valid(rules, state) || command.targets.empty() ||
	    !rules.abilities.contains(command.ability)) return std::nullopt;
	const auto actor = find(rules, command.actor);
	if (!actor || actor->disabled || !state.members.at(actor->id).hp) return std::nullopt;

	const auto skill = rules.abilities.at(command.ability);
	if (skill.effect == Effect::Strike && actor->side == Side::Enemy &&
	    !rules.enemy_level_divisor) return std::nullopt;
	std::set<CombatantId> seen;
	for (auto id : command.targets) {
		const auto target = find(rules, id);
		if (!target || !seen.insert(id).second || !state.members.at(id).hp) return std::nullopt;
		if ((target->side == actor->side) != (skill.effect == Effect::Heal)) return std::nullopt;
	}

	std::vector<ActionResult> results;
	results.reserve(command.targets.size());
	for (auto id : command.targets) {
		results.push_back(apply(rules, state, *actor, *find(rules, id), skill, command.critical));
	}
	return results;
}
}
