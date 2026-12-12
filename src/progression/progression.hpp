#pragma once

#include "inventory/inventory.hpp"

#include <array>
#include <expected>
#include <set>
#include <vector>

namespace reborn::progression {
enum class CharacterId : std::uint32_t {};
enum class Slot { Weapon, Shield, Helmet, Armor, Accessory, SecondAccessory };
enum class Resistance { Fire, Frost, Electric, Earth, Wind, Holy, Psionic, Status, Death };

struct Stats {
	std::int16_t max_hp = 0, max_ap = 0, power = 0, defense = 0, agility = 0, intelligence = 0;
	bool operator==(const Stats&) const = default;
};

struct Growth {
	std::uint32_t cost;
	Stats gains;
	Stats modifiers{};
};

using Resistances = std::map<Resistance, std::int16_t>;
struct CharacterDefinition {
	Stats base;
	std::vector<Growth> curve;
	Resistances resistances;
};

struct Equipment {
	Slot slot;
	std::set<CharacterId> users;
	std::uint16_t weight;
	Stats bonuses;
	// Zero grants immunity. Omitted entries have no effect.
	Resistances modifiers;
};

struct Rules {
	std::map<CharacterId, CharacterDefinition> characters;
	std::map<inventory::ItemId, Equipment> equipment;
};

struct Member {
	CharacterId id;
	std::uint64_t experience;
	std::uint16_t hp, ap;
	std::uint16_t fatigue = 0;
	std::array<inventory::ItemId, 6> gear{};
	bool operator==(const Member&) const = default;
};
using Party = std::vector<Member>;

struct Profile {
	std::size_t level;
	Stats stats;
	Resistances resistances;
};

enum class Error { InvalidMember, InvalidCurve, InvalidGear, InvalidParty, Unavailable, Overflow };

// Rebuild from level one, applying each earned row and equipped slot in order.
std::expected<Profile, Error> profile(const Rules&, const Member&);
// Requires unique members and exactly one slot for each equipped copy in a valid bag.
bool valid(const Rules&, const Party&, const inventory::Bag&);
// Award experience without refilling HP or AP. Return the resulting level.
std::expected<std::size_t, Error> advance(const Rules&, Member&, std::uint64_t amount);
// Use a zero item to unequip. Errors leave the entire party and bag unchanged.
std::expected<void, Error> equip(const Rules&, Party&, inventory::Bag&, CharacterId, Slot,
                                 inventory::ItemId);
}
