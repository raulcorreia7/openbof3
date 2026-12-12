#include "scenario/events.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace reborn::scenario {
namespace {

constexpr std::uint32_t save_version = 1;

bool valid(const Definition& definition, const Conditions& conditions) {
	return std::ranges::all_of(conditions.flags, [&](auto flag) {
		return definition.flags.contains(flag.first);
	}) && std::ranges::all_of(conditions.quests, [&](auto quest) {
		return definition.quests.contains(quest.first) && quest.second <= Stage::Failed;
	});
}

bool includes(const auto& current, const auto& required) {
	return std::ranges::all_of(required, [&](auto entry) {
		const auto found = current.find(entry.first);
		return found != current.end() && found->second == entry.second;
	});
}

}

Events::Events(Definition definition)
	: definition_(std::move(definition)),
	  state_{save_version, definition_.identity, definition_.revision, {}, {}} {
	if (!definition_.identity || !definition_.revision || definition_.flags.contains(FlagId{}) ||
	    definition_.quests.contains(QuestId{})) {
		throw std::invalid_argument("Invalid scenario identity or state ID");
	}
	for (const auto& [id, event] : definition_.events) {
		if (id == EventId{} || (event.repeat != Repeat::Once && event.repeat != Repeat::Always) ||
		    !valid(definition_, event.guards) || !valid(definition_, event.effects)) {
			throw std::invalid_argument("Invalid scenario event");
		}
	}
	for (auto id : definition_.flags) state_.values.flags.emplace(id, false);
	for (auto id : definition_.quests) state_.values.quests.emplace(id, Stage::Dormant);
}

bool Events::matches(const Conditions& conditions) const {
	return includes(state_.values.flags, conditions.flags) &&
	       includes(state_.values.quests, conditions.quests);
}

std::expected<void, EventError> Events::apply(EventId id) {
	const auto found = definition_.events.find(id);
	if (found == definition_.events.end()) return std::unexpected(EventError::Unknown);
	if (state_.consumed.contains(id)) return std::unexpected(EventError::Consumed);

	const auto& event = found->second;
	if (!matches(event.guards)) return std::unexpected(EventError::Unmet);

	if (event.repeat == Repeat::Once) state_.consumed.insert(id);
	for (auto [key, value] : event.effects.flags) state_.values.flags.at(key) = value;
	for (auto [key, value] : event.effects.quests) state_.values.quests.at(key) = value;
	return {};
}

bool Events::restore(const Snapshot& snapshot) {
	if (snapshot.version != save_version || snapshot.identity != definition_.identity ||
	    snapshot.revision != definition_.revision ||
	    snapshot.values.flags.size() != definition_.flags.size() ||
	    snapshot.values.quests.size() != definition_.quests.size() ||
	    !valid(definition_, snapshot.values)) return false;

	for (auto id : snapshot.consumed) {
		const auto found = definition_.events.find(id);
		if (found == definition_.events.end() || found->second.repeat != Repeat::Once) return false;
	}
	state_ = Snapshot(snapshot);
	return true;
}

}
