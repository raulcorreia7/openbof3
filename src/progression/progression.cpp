#include "progression/progression.hpp"

#include <algorithm>
#include <limits>
#include <ranges>
#include <utility>

namespace reborn::progression {
namespace {
constexpr auto fields = std::array{&Stats::max_hp, &Stats::max_ap, &Stats::power,
                                   &Stats::defense, &Stats::agility, &Stats::intelligence};

bool compatible(const Equipment& gear, Slot slot, CharacterId id) {
	if (slot == Slot::SecondAccessory) slot = Slot::Accessory;
	return gear.slot == slot && gear.users.contains(id);
}

void apply(Profile& result, const Equipment& gear) {
	auto& stats = result.stats;
	stats.agility = std::max(0, stats.agility - gear.weight);
	for (auto field : fields) {
		stats.*field = std::clamp(stats.*field + gear.bonuses.*field, 0, 999);
	}
	for (auto [kind, delta] : gear.modifiers) {
		auto& value = result.resistances[kind];
		if (!delta) value = 7;
		else if (value < 6) value = std::clamp(value + delta, 0, 6);
	}
}

void clamp_points(Member& member, const Stats& stats) {
	member.hp = std::min<int>(member.hp, stats.max_hp);
	member.ap = std::min<int>(member.ap, stats.max_ap);
}
}

std::expected<Profile, Error> profile(const Rules& rules, const Member& member) {
	const auto found = rules.characters.find(member.id);
	if (found == rules.characters.end() || member.id == CharacterId{} || member.fatigue > 10)
		return std::unexpected(Error::InvalidMember);

	const auto& definition = found->second;
	Profile result{1, definition.base, definition.resistances};
	auto& stats = result.stats;
	for (auto field : fields) {
		if (stats.*field < 0 || stats.*field > 999) return std::unexpected(Error::InvalidCurve);
	}
	for (auto value : definition.resistances | std::views::values) {
		if (value < 0 || value > 7) return std::unexpected(Error::InvalidCurve);
	}

	if (std::ranges::contains(definition.curve, 0u, &Growth::cost))
		return std::unexpected(Error::InvalidCurve);
	auto remaining = member.experience;
	for (const auto& row : definition.curve) {
		if (remaining < row.cost) break;
		remaining -= row.cost;
		++result.level;
		for (auto field : fields) {
			const auto gain = std::max(0, row.gains.*field + row.modifiers.*field);
			stats.*field = std::min(999, stats.*field + gain);
		}
	}

	const int fatigue_loss = (stats.max_hp * member.fatigue + 5) / 10;
	for (std::size_t i = 0; i < member.gear.size(); ++i) {
		const auto item = member.gear[i];
		if (item == inventory::ItemId{}) continue;
		const auto gear = rules.equipment.find(item);
		if (gear == rules.equipment.end() || !compatible(gear->second, Slot(i), member.id))
			return std::unexpected(Error::InvalidGear);
		apply(result, gear->second);
	}
	stats.max_hp = std::max(0, stats.max_hp - fatigue_loss);
	return result;
}

bool valid(const Rules& rules, const Party& party, const inventory::Bag& bag) {
	if (party.empty()) return false;
	std::set<CharacterId> seen;
	std::map<inventory::ItemId, std::size_t> equipped;
	for (const auto& member : party) {
		const auto current = profile(rules, member);
		if (!current || !seen.insert(member.id).second || member.hp > current->stats.max_hp ||
		    member.ap > current->stats.max_ap) return false;
		for (auto id : member.gear) {
			if (id == inventory::ItemId{}) continue;
			if (!bag.stacks.contains(id)) return false;
			++equipped[id];
		}
	}
	for (const auto& [id, stack] : bag.stacks) {
		if (stack.equipped != equipped[id] ||
		    stack.held > std::numeric_limits<std::uint32_t>::max() - stack.equipped) return false;
	}
	return true;
}

std::expected<std::size_t, Error> advance(const Rules& rules, Member& member, std::uint64_t amount) {
	if (amount > std::numeric_limits<std::uint64_t>::max() - member.experience)
		return std::unexpected(Error::Overflow);
	auto next = member;
	next.experience += amount;
	const auto result = profile(rules, next);
	if (!result) return std::unexpected(result.error());
	clamp_points(next, result->stats);
	member = next;
	return result->level;
}

std::expected<void, Error> equip(const Rules& rules, Party& party, inventory::Bag& bag,
                                 CharacterId id, Slot slot, inventory::ItemId item) {
	if (!valid(rules, party, bag)) return std::unexpected(Error::InvalidParty);
	const auto member = std::ranges::find(party, id, &Member::id);
	if (member == party.end()) return std::unexpected(Error::InvalidMember);
	const auto index = std::to_underlying(slot);
	if (index < 0 || std::size_t(index) >= member->gear.size()) return std::unexpected(Error::InvalidGear);

	auto next = *member;
	const auto previous = std::exchange(next.gear[index], item);
	if (previous == item) return {};
	const auto result = profile(rules, next);
	if (!result) return std::unexpected(result.error());

	if (item != inventory::ItemId{}) {
		auto incoming = bag.stacks.find(item);
		if (incoming == bag.stacks.end() || !incoming->second.held)
			return std::unexpected(Error::Unavailable);
		--incoming->second.held;
		++incoming->second.equipped;
	}
	if (previous != inventory::ItemId{}) {
		auto& returned = bag.stacks.at(previous);
		--returned.equipped;
		++returned.held;
	}
	clamp_points(next, result->stats);
	*member = next;
	return {};
}
}
