#include "scenario/dialogue.hpp"

#include <stdexcept>

using namespace reborn::scenario;
using namespace reborn::localization;

void check(bool success, const char* message) {
	if (!success) throw std::runtime_error(message);
}

int main() {
	const DialogueId id{7};
	const Key line{10}, first{11}, second{12};
	const ChoiceId yes{9}, no{1};
	const Dialogue dialogue{id, line, {{yes, first, EventId{5}}, {no, second, EventId{6}}}};
	const Strings base{{line, "Continue?"}, {first, "Yes"}, {second, "No"}};
	const auto prompt = Prompt::resolve(dialogue, Catalog(base, {{line, "Verder?"}, {first, "Ja"}}));
	check(prompt && prompt->line() == "Verder?" && prompt->options().size() == 2 &&
	      prompt->options()[0].id == yes && prompt->options()[0].label == "Ja" &&
	      prompt->options()[1].label == "No", "locale fallback or choice order");
	check(Prompt::resolve(dialogue, Catalog(base, {{line, ""}}))->line().empty(), "empty translation");
	auto missing = Prompt::resolve(dialogue, Catalog({{line, "?"}, {second, "N"}}));
	check(!missing && missing.error() == first, "silent missing label");
	auto duplicate = dialogue;
	duplicate.choices.push_back(dialogue.choices.front());
	try {
		(void)Prompt::resolve(duplicate, Catalog(base));
		throw std::runtime_error("accepted duplicate choice");
	} catch (const std::invalid_argument&) {
	}

	const Conditions enabled{{{FlagId{3}, true}}, {}};
	Events events({25, 1, {FlagId{3}}, {}, {
		{EventId{5}, {Repeat::Once, {}, enabled}},
		{EventId{6}, {Repeat::Once, enabled, {}}}
	}});
	Script script({id, id, End{}});
	const auto before = events.save();
	check(prompt->answer(script, events, yes) == std::unexpected(AnswerError::Stale), "early choice");
	check(script.tick(events) == Yield{id} &&
	      prompt->answer(script, events, std::nullopt) && events.save() == before, "cancel");
	check(script.tick(events) == Yield{id}, "next prompt");
	check(prompt->answer(script, events, ChoiceId{2}) == std::unexpected(AnswerError::InvalidChoice) &&
	      prompt->answer(script, events, no) == std::unexpected(AnswerError::Unmet) &&
	      events.save() == before && script.pending(id), "rejected choice advanced");
	check(prompt->answer(script, events, yes) && events.matches(enabled) &&
	      script.tick(events) == Yield{End{}}, "selected wrong event");
	check(prompt->answer(script, events, no) == std::unexpected(AnswerError::Stale), "late choice");
}
