#include "scenario/dialogue.hpp"

#include <stdexcept>

namespace reborn::scenario {

std::expected<Prompt, localization::Key>
Prompt::resolve(const Dialogue& dialogue, const localization::Catalog& catalog) {
	if (dialogue.id == DialogueId{}) throw std::invalid_argument("Invalid dialogue ID");
	const auto* line = catalog.find(dialogue.line);
	if (!line) return std::unexpected(dialogue.line);

	Prompt prompt(dialogue.id);
	prompt.line_ = *line;
	for (const auto& choice : dialogue.choices) {
		if (choice.id == ChoiceId{} || choice.event == EventId{} ||
		    !prompt.bindings_.emplace(choice.id, choice.event).second) {
			throw std::invalid_argument("Invalid dialogue choice");
		}
		const auto* label = catalog.find(choice.label);
		if (!label) return std::unexpected(choice.label);
		prompt.options_.push_back({choice.id, *label});
	}
	return prompt;
}

std::expected<void, AnswerError>
Prompt::answer(Script& script, Events& events, std::optional<ChoiceId> choice) const {
	if (!script.pending(id_)) return std::unexpected(AnswerError::Stale);
	if (choice) {
		const auto found = bindings_.find(*choice);
		if (found == bindings_.end()) return std::unexpected(AnswerError::InvalidChoice);

		const auto result = events.apply(found->second);
		if (!result) {
			switch (result.error()) {
			case EventError::Unknown: return std::unexpected(AnswerError::UnknownEvent);
			case EventError::Consumed: return std::unexpected(AnswerError::Consumed);
			case EventError::Unmet: return std::unexpected(AnswerError::Unmet);
			}
		}
	}
	(void)script.acknowledge(id_);
	return {};
}

}
