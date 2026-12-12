#include "battle/battle.hpp"

#include <stdexcept>

using namespace reborn::battle;

void check(bool success, const char* message) {
	if (!success) throw std::runtime_error(message);
}

void consecutive_actions() {
	const CombatantId hero{11}, foe{12};
	const AbilityId strike{1}, poison{2};
	Rules rules{};
	rules.slots = {
		{hero, Side::Party, 100, 1, 10, 0, 0, 10},
		{foe, Side::Enemy, 100, 10, 8, 0, 24},
	};
	rules.slots[0].evasion = 43;
	rules.slots[1].status_percent = -1;
	rules.abilities = {{strike, {Effect::Strike}}, {poison, {Effect::Poison}}};
	rules.priority_percent[0] = 100;
	rules.enemy_bonus[0][10] = 3;
	rules.enemy_level_divisor = 5;
	rules.melee_scale[1] = 320;

	// Synthetic draws in source call order. Distinct indices make swaps observable.
	State state{98, {{hero, {100}}, {foe, {100}}}};
	auto expected = state;
	expected.seed = 770323955; // 11754 & 15 selects +3.
	check(turn_order(rules, state, {}) == std::vector{foe, hero} && state == expected,
	      "initiative trace");

	// 22043 selects a level bonus of 6, 22310 adds zero, 29921 selects scale 320.
	// 16744 gives 44, just above evasion. Round (24 - 10 + 6) * 205 * 320 / 65536.
	expected.seed = 1097350735;
	expected.members.at(hero).hp = 80;
	check(resolve(rules, state, {foe, strike, {hero}}) ==
	      std::vector<ActionResult>{{hero, -20, true, false}} && state == expected, "hit trace");

	expected.members.at(foe).poisoned = true;
	check(resolve(rules, state, {hero, poison, {foe}}) ==
	      std::vector<ActionResult>{{foe, 0, true, true}} && state == expected, "no-draw trace");
}

int main() {
	consecutive_actions();
	const CombatantId a{1}, b{2}, c{3}, d{4};
	const AbilityId bolt{11}, mend{12}, venom{13}, strike{14};
	Rules rules{};
	rules.slots = {
		{a, Side::Party, 100, 10, 4, 50, 20},
		{b, Side::Party, 100, 9, 10, 0},
		{c, Side::Enemy, 100, 10, 8, 100, 0, 5},
		{d, Side::Enemy, 100, 1, 25, 0},
	};
	rules.abilities = {{bolt, {Effect::Damage, Priority::First, 30}},
	                   {mend, {Effect::Heal, Priority::Quick, 15}},
	                   {venom, {Effect::Poison}}, {strike, {Effect::Strike}}};
	rules.priority_percent = {{0, 100}, {10, 150}};
	rules.enemy_bonus[0] = {};
	rules.enemy_bonus[10][6] = 3;
	rules.spell_percent.fill(100);
	rules.spell_percent[6] = 110;
	rules.melee_scale.fill(256);
	const State initial{1, {{a, {95}}, {b, {50}}, {c, {100}}, {d, {0}}}};
	auto state = initial;
	check(turn_order(rules, state, {{a, bolt}}) == std::vector{c, b, a} &&
	      state.seed == 1103527590u, "11 displaces first of two 10s, skip KO");
	state = initial;
	rules.slots[2].disabled = true;
	check(turn_order(rules, state, {{a, bolt}}) == std::vector{a, b} && state == initial,
	      "direct ties retain slot order");
	rules.slots[2].disabled = false;
	state.seed = 1103527590u;
	rules.slots[0].preemptive = true;
	check(turn_order(rules, state, {}, true) == std::vector{a} && state.seed == 1103527590u,
	      "preemptive filtering");

	state = initial;
	auto& enemy = rules.slots[2];
	enemy.damage_percent = 75;
	enemy.guarded = true;
	check(!resolve(rules, state, {a, bolt, {c, d}}) && state == initial, "invalid last target");
	check(!resolve(rules, state, {a, bolt, {c, c}}) && state == initial, "duplicate target");
	state.members.at(d).hp = 20;
	const auto damage = resolve(rules, state, {a, bolt, {c, d}});
	// 30 * 150 * .80 * .75 * 110 / 10000 = 29 before guarding.
	check(damage == std::vector<ActionResult>{{c, -14, true, false}, {d, -20, true, false}} &&
	      state.seed == 2524885223u, "damage in target order and KO");
	rules.slots[1].heal_percent = 80;
	check(resolve(rules, state, {a, mend, {a, b}}) ==
	      std::vector<ActionResult>{{a, 5, true, false}, {b, 18, true, false}} &&
	      state.seed == 2524885223u, "heal rate and max HP without a draw");

	enemy.status_percent = 20;
	// floor(60 * 105 * 20 / 10000) = 12. Draw 13 misses.
	check(!resolve(rules, state, {a, venom, {c}}).value().front().hit &&
	      state.seed == 662824084u, "resisted poison");
	enemy.status_percent = -1;
	check(resolve(rules, state, {a, venom, {c}}).value().front().added_poison &&
	      !resolve(rules, state, {a, venom, {c}}).value().front().added_poison &&
	      state.seed == 662824084u, "unconditional status skips draw, no duplicate");

	state = initial;
	enemy.damage_percent = 100;
	rules.slots[0].accuracy = 13;
	check(!resolve(rules, state, {a, strike, {c}}).value().front().hit &&
	      state.seed == 662824084u && state.members.at(c).hp == 100, "accuracy boundary");
	state = initial;
	// round(15 * 205/256) * 2 + round(21 * 205/256) / 4 = 28.
	check(resolve(rules, state, {a, strike, {c}, true}).value().front().hp_delta == -28 &&
	      state.seed == 3295386429u, "critical rerolls base without accuracy or defense");

	state = initial;
	enemy.power = 24;
	rules.slots[0].defense = 12;
	rules.slots[1].defense = 4;
	rules.enemy_level_divisor = 5;
	rules.defensive_formation = true;
	// Defense (8 + 12) / 2, level bonus 10 * 2 / 5. Round 18 * 205/256 to 14.
	check(resolve(rules, state, {c, strike, {a}}).value().front().hp_delta == -11 &&
	      state.seed == 3295386429u, "enemy level roll, party defense and formation");
}
