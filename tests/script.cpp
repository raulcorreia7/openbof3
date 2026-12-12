#include "scenario/script.hpp"

#include <stdexcept>
#include <utility>

using namespace reborn::scenario;

void check(bool success, const char* message) {
	if (!success) throw std::runtime_error(message);
}

int main() {
	const DialogueId prompt{9};
	const Move walk{ActorId{3}, PathId{6}};
	const EventId set{7}, need{8};
	const Conditions open{{{FlagId{1}, true}}, {}};
	const Definition rules{42, 1, {FlagId{1}}, {}, {
		{set, {Repeat::Once, {}, open}},
		{need, {Repeat::Once, open, {}}}
	}};
	Events events(rules);
	Script script({prompt, Wait{2}, walk, set, End{}});
	auto tick = [&](Yield expected) {
		check(script.tick(events) == expected, "wrong yield or tick");
	};
	check(!script.acknowledge(prompt), "acknowledged before first yield");
	tick(prompt);
	check(!script.acknowledge(walk) && !script.acknowledge(DialogueId{8}), "wrong dialogue");
	tick(prompt);
	check(script.acknowledge(prompt) && !script.acknowledge(prompt), "dialogue acknowledgement");
	tick(Wait{2});
	auto replay = script;
	tick(Wait{1});
	tick(walk);
	check(!script.acknowledge(Move{walk.actor, PathId{7}}), "wrong path");
	tick(walk);
	check(script.acknowledge(walk) && !events.matches(open), "early effect");
	tick(set);
	check(events.matches(open), "missing effect");
	tick(End{});
	tick(End{});

	Events resumed(rules);
	check(replay.tick(resumed) == Yield{Wait{1}} && replay.tick(resumed) == Yield{walk} &&
	      replay.acknowledge(walk) && replay.tick(resumed) == Yield{set} &&
	      resumed.save() == events.save(), "mid-wait replay diverged");

	Events blocked(rules);
	Script retry({need, EventId{99}, End{}});
	check(retry.tick(blocked) == std::unexpected(EventError::Unmet), "silent failed guard");
	check(blocked.apply(set) && retry.tick(blocked) == Yield{need}, "retry skipped event");
	check(retry.tick(blocked) == std::unexpected(EventError::Unknown), "unknown event skipped");

	auto reject = [](std::vector<Instruction> ops) {
		try {
			Script invalid(std::move(ops));
		} catch (const std::invalid_argument&) {
			return;
		}
		throw std::runtime_error("accepted invalid script");
	};
	reject({});
	reject({set});
	reject({End{}, End{}});
	reject({set, std::monostate{}, End{}});
	reject({Wait{0}, End{}});
	reject({Move{ActorId{}, PathId{9}}, End{}});
	reject({DialogueId{}, End{}});
}
