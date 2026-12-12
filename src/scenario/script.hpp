#pragma once

#include "scenario/events.hpp"

#include <cstddef>
#include <variant>
#include <vector>

namespace reborn::scenario {

enum class DialogueId : std::uint32_t {};
enum class ActorId : std::uint32_t {};
enum class PathId : std::uint32_t {};

struct Move {
	ActorId actor;
	PathId path;
	bool operator==(const Move&) const = default;
};
struct Wait {
	std::uint32_t ticks;
	bool operator==(const Wait&) const = default;
};
struct End {
	bool operator==(const End&) const = default;
};

// Cooked instructions. An unrecognized required opcode maps to monostate.
using Instruction = std::variant<std::monostate, EventId, DialogueId, Move, Wait, End>;
using Yield = std::variant<EventId, DialogueId, Move, Wait, End>;

class Script {
public:
	// Validates the whole program before execution. Throws invalid_argument
	// for unsupported instructions, zero operands or a missing/early End.
	explicit Script(std::vector<Instruction> program);

	// One instruction per logical tick. Wait yields the remaining ticks
	// including this one. Failed events leave the cursor in place for retry.
	// Dialogue and movement yield repeatedly until explicitly acknowledged.
	[[nodiscard]] std::expected<Yield, EventError> tick(Events& events);
	[[nodiscard]] bool pending(DialogueId id) const;
	[[nodiscard]] bool acknowledge(DialogueId id);
	[[nodiscard]] bool acknowledge(Move move);

private:
	std::vector<Instruction> program_;
	std::size_t cursor_ = 0;
	std::uint32_t remaining_ = 0;
	bool pending_ = false;
};

}
