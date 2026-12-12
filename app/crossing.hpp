#pragma once

#include "ui/duel.hpp"

namespace reborn::app {
// Original encounter for the meadow crossing.
inline ui::Duel crossing() {
	const CombatantId traveler{1}, lookout{2};
	const AbilityId pulse{1};
	BattleRules rules{};
	rules.slots = {{traveler, Side::Party, 40, 1, 8, 10}, {lookout, Side::Enemy, 25, 1, 6, 0}};
	rules.abilities = {{pulse, {Effect::Damage, Priority::Normal, 10}}};
	rules.priority_percent[0] = 100;
	rules.enemy_bonus[0] = {};
	rules.spell_percent.fill(100);
	return {std::move(rules), {1, {{traveler, {40}}, {lookout, {25}}}}, pulse};
}
}
