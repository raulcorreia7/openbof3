#include "scenario/script.hpp"

#include <stdexcept>
#include <utility>

namespace reborn::scenario {
namespace {

struct Valid {
	bool operator()(std::monostate) const { return false; }
	bool operator()(EventId id) const { return id != EventId{}; }
	bool operator()(DialogueId id) const { return id != DialogueId{}; }
	bool operator()(Move move) const { return move.actor != ActorId{} && move.path != PathId{}; }
	bool operator()(Wait wait) const { return wait.ticks != 0; }
	bool operator()(End) const { return true; }
};

}

Script::Script(std::vector<Instruction> program) : program_(std::move(program)) {
	if (program_.empty() || !std::holds_alternative<End>(program_.back())) {
		throw std::invalid_argument("Missing script terminator");
	}
	for (std::size_t i = 0; i < program_.size(); ++i) {
		const auto& op = program_[i];
		if (!std::visit(Valid{}, op) ||
		    (std::holds_alternative<End>(op) && i + 1 != program_.size())) {
			throw std::invalid_argument("Invalid script instruction");
		}
	}
}

std::expected<Yield, EventError> Script::tick(Events& events) {
	const auto& op = program_[cursor_];
	if (auto id = std::get_if<EventId>(&op)) {
		auto result = events.apply(*id);
		if (!result) return std::unexpected(result.error());
		++cursor_;
		return *id;
	}
	if (auto wait = std::get_if<Wait>(&op)) {
		if (!remaining_) remaining_ = wait->ticks;
		const Wait current{remaining_};
		if (--remaining_ == 0) ++cursor_;
		return current;
	}
	if (std::holds_alternative<End>(op)) return End{};

	pending_ = true;
	if (auto id = std::get_if<DialogueId>(&op)) return *id;
	return std::get<Move>(op);
}

bool Script::pending(DialogueId id) const {
	return pending_ && program_[cursor_] == Instruction{id};
}

bool Script::acknowledge(DialogueId id) {
	if (!pending(id)) return false;
	pending_ = false;
	++cursor_;
	return true;
}

bool Script::acknowledge(Move move) {
	if (!pending_ || program_[cursor_] != Instruction{move}) return false;
	pending_ = false;
	++cursor_;
	return true;
}

}
