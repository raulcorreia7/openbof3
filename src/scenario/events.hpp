#pragma once

#include <cstdint>
#include <expected>
#include <map>
#include <set>

namespace reborn::scenario {

enum class FlagId : std::uint32_t {};
enum class QuestId : std::uint32_t {};
enum class EventId : std::uint32_t {};
enum class Stage : std::uint8_t { Dormant, Active, Completed, Failed };
enum class Repeat { Once, Always };

// All guards must match before any effects take place.
struct Conditions {
	std::map<FlagId, bool> flags;
	std::map<QuestId, Stage> quests;
	bool operator==(const Conditions&) const = default;
};

struct Event {
	Repeat repeat = Repeat::Once;
	Conditions guards;
	Conditions effects;
};

// Identity and revision come from the cooked content. IDs are nonzero.
struct Definition {
	std::uint64_t identity;
	std::uint32_t revision;
	std::set<FlagId> flags;
	std::set<QuestId> quests;
	std::map<EventId, Event> events;
};

// In-memory save component. The outer save codec owns serialization.
struct Snapshot {
	std::uint32_t version;
	std::uint64_t identity;
	std::uint32_t revision;
	Conditions values;
	std::set<EventId> consumed;
	bool operator==(const Snapshot&) const = default;
};

enum class EventError { Unknown, Consumed, Unmet };

class Events {
public:
	// Throws invalid_argument on invalid IDs, references or enum values.
	explicit Events(Definition definition);
	[[nodiscard]] bool matches(const Conditions& conditions) const;
	[[nodiscard]] std::expected<void, EventError> apply(EventId id);
	[[nodiscard]] Snapshot save() const { return state_; }
	// Reject incompatible or malformed saves without changing current progress.
	[[nodiscard]] bool restore(const Snapshot& snapshot);

private:
	Definition definition_;
	Snapshot state_;
};

}
