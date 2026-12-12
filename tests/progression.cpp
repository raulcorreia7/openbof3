#include "progression/progression.hpp"

#include <limits>
#include <stdexcept>

using namespace reborn::progression;
namespace inv = reborn::inventory;

void check(bool success, const char* message) {
	if (!success) throw std::runtime_error(message);
}

int main() {
	const CharacterId lead{8}, ally{9};
	const inv::ItemId heavy{21}, light{22}, charm{23}, other{24};
	const auto fire = Resistance::Fire;
	const auto frost = Resistance::Frost;
	Rules rules;
	rules.characters[lead] = {
		{35, 10, 990, 12, 4, 5},
		{{10, {5, 2, 8, 1, 0, 3}, {0, -4, 1, 0, 0, -1}},
		 {20, {5, 1, 1, 1, 2, 2}}},
		{{fire, 5}, {frost, 1}},
	};
	rules.characters[ally] = rules.characters.at(lead);
	rules.equipment[heavy] = {Slot::Weapon, {lead}, 12, {.power = 20}, {{fire, 2}}};
	rules.equipment[light] = {Slot::Weapon, {lead}, 1, {.agility = 2}, {}};
	rules.equipment[charm] = {Slot::Accessory, {lead}, 1, {.max_hp = 10, .agility = 5},
	                          {{fire, -1}, {frost, 0}}};
	rules.equipment[other] = {Slot::Weapon, {ally}, 1, {}, {}};

	Party party{{lead, 0, 30, 8, 1}, {ally, 0, 35, 9}};
	auto& hero = party.front();
	check(profile(rules, hero)->stats.max_hp == 31, "fatigue rounds half up");
	check(advance(rules, hero, 9) == 1, "before threshold");
	check(advance(rules, hero, 1) == 2 && profile(rules, hero)->stats == Stats{36,10,999,13,4,7},
	      "exact threshold with nonnegative growth and fatigue");
	check(advance(rules, hero, 19) == 2 && advance(rules, hero, 1) == 3 &&
	      profile(rules, hero)->stats == Stats{40,11,999,14,6,9} && hero.hp == 30 && hero.ap == 8,
	      "cumulative cost, cap and current points");
	check(advance(rules, party.back(), 100) == 3, "multiple levels and final row");
	const auto before = hero;
	check(advance(rules, hero, std::numeric_limits<std::uint64_t>::max()) ==
	      std::unexpected(Error::Overflow) && hero == before, "experience overflow");

	inv::Bag bag{0, 4, {{heavy, {1}}, {light, {1}}, {charm, {1}}, {other, {1}}}};
	check(equip(rules, party, bag, lead, Slot::Weapon, heavy).has_value() &&
	      equip(rules, party, bag, lead, Slot::SecondAccessory, charm).has_value(), "equip");
	const auto wearing = profile(rules, hero).value();
	check(wearing.stats.agility == 5 && wearing.stats.max_hp == 50 &&
	      wearing.resistances.at(fire) == 6 && wearing.resistances.at(frost) == 7,
	      "weight before bonus, locked resistance and immunity");

	const auto snapshot = party;
	const auto owned = bag;
	check(!equip(rules, party, bag, lead, Slot::Accessory, charm) &&
	      !equip(rules, party, bag, lead, Slot::Weapon, other) &&
	      !equip(rules, party, bag, lead, Slot::Shield, light) &&
	      party == snapshot && bag == owned, "missing, restricted and wrong slot are atomic");
	check(equip(rules, party, bag, lead, Slot::Weapon, light).has_value() &&
	      bag.stacks.at(heavy) == inv::Stack{1, 0} && bag.stacks.at(light) == inv::Stack{0, 1},
	      "swap returns old item");
	hero.hp = 50;
	check(equip(rules, party, bag, lead, Slot::SecondAccessory, {}).has_value() &&
	      hero.hp == 40 && profile(rules, hero)->stats.agility == 7 && valid(rules, party, bag),
	      "unequip clamps HP and rebuilds once");
	bag.stacks.at(heavy).equipped = 1;
	check(!valid(rules, party, bag), "orphan equipped count");
}
