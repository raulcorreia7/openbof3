#pragma once

#include "localization/catalog.hpp"
#include "scenario/script.hpp"

#include <optional>
#include <string>

namespace reborn::scenario {

enum class ChoiceId : std::uint32_t {};
struct Choice {
	ChoiceId id;
	localization::Key label;
	EventId event;
};

struct Dialogue {
	DialogueId id;
	localization::Key line;
	std::vector<Choice> choices;
};

struct Option {
	ChoiceId id;
	std::string label;
};

enum class AnswerError { Stale, InvalidChoice, UnknownEvent, Consumed, Unmet };

// Owns the resolved text and choice-to-event bindings across locale changes.
class Prompt {
public:
	// Returns the first missing key. Malformed definitions throw invalid_argument.
	[[nodiscard]] static std::expected<Prompt, localization::Key>
	resolve(const Dialogue& dialogue, const localization::Catalog& catalog);

	[[nodiscard]] const std::string& line() const { return line_; }
	[[nodiscard]] const std::vector<Option>& options() const { return options_; }

	// A null choice dismisses the prompt without effects. A rejected
	// selection leaves the script waiting and progress unchanged.
	[[nodiscard]] std::expected<void, AnswerError>
	answer(Script& script, Events& events, std::optional<ChoiceId> choice) const;

private:
	explicit Prompt(DialogueId id) : id_(id) {}
	DialogueId id_;
	std::string line_;
	std::vector<Option> options_;
	std::map<ChoiceId, EventId> bindings_;
};

}
