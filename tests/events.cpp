#include "scenario/events.hpp"

#include <stdexcept>

using namespace reborn::scenario;

void check(bool success, const char* message) {
	if (!success) throw std::runtime_error(message);
}

int main() {
	const FlagId open{3};
	const QuestId delivery{5};
	const EventId accept{1}, finish{7}, unlock{8};
	const Conditions active{{}, {{delivery, Stage::Active}}};
	const Conditions ready{{{open, true}}, {{delivery, Stage::Active}}};
	Definition rules{42, 3, {open}, {delivery}, {
		{accept, {Repeat::Once, {}, active}},
		{unlock, {Repeat::Always, active, {{{open, true}}, {}}}},
		{finish, {Repeat::Once, ready, {{{open, false}}, {{delivery, Stage::Completed}}}}}
	}};
	Events events(rules);
	auto rejected = [&](EventId id, EventError reason) {
		const auto before = events.save();
		check(events.apply(id) == std::unexpected(reason) && events.save() == before,
		      "rejected event modified progress or returned the wrong reason");
	};
	rejected(EventId{99}, EventError::Unknown);
	rejected(unlock, EventError::Unmet);
	check(events.apply(accept) && events.matches(active), "activate quest");
	rejected(finish, EventError::Unmet);
	check(events.apply(unlock) && events.apply(unlock) && events.matches(ready), "repeatable event");
	const auto saved = events.save();
	check(events.apply(finish) && events.matches({{{open, false}}, {{delivery, Stage::Completed}}}),
	      "complete quest and clear flag");
	check(events.restore(saved) && events.save() == saved, "round trip");
	rejected(accept, EventError::Consumed);
	check(events.apply(finish).has_value(), "resume from save");

	auto corrupt = [&](auto change) {
		auto invalid = saved;
		change(invalid);
		const auto before = events.save();
		check(!events.restore(invalid) && events.save() == before, "invalid save changed progress");
	};
	corrupt([](auto& s) { ++s.version; });
	corrupt([](auto& s) { ++s.identity; });
	corrupt([](auto& s) { ++s.revision; });
	corrupt([](auto& s) { s.values.flags.clear(); });
	corrupt([](auto& s) { s.values.quests.clear(); });
	corrupt([](auto& s) { s.values.flags = {{FlagId{10}, true}}; });
	corrupt([&](auto& s) { s.values.quests.at(delivery) = Stage{99}; });
	corrupt([&](auto& s) { s.consumed.insert(unlock); });
	corrupt([](auto& s) { s.consumed.insert(EventId{77}); });

	rules.flags.clear();
	try {
		Events invalid(rules);
	} catch (const std::invalid_argument&) {
		return 0;
	}
	throw std::runtime_error("accepted a dangling event effect");
}
