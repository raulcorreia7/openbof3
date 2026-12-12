#pragma once

namespace reborn::field {
struct Cell {
	int x, y;
	bool operator==(const Cell&) const = default;
};

enum class Direction { North, South, East, West };
enum class Trigger { None, Market, Crossing };

struct Meadow {
	Cell player{8, 6};
	// Only a successful step onto a marked tile emits a trigger.
	Trigger walk(Direction direction);
};
}
