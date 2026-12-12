#include "field/terrain.hpp"

namespace reborn::field {
Trigger Meadow::walk(Direction direction) {
	auto next = player;
	switch (direction) {
	case Direction::North: --next.y; break;
	case Direction::South: ++next.y; break;
	case Direction::East: ++next.x; break;
	case Direction::West: --next.x; break;
	}
	if (next.x < 0 || next.y < 0 || next.x >= columns || next.y >= rows ||
	    next == keeper || next == lookout || map[next.y][next.x] == '~') return Trigger::None;

	player = next;
	switch (map[next.y][next.x]) {
	case 'M': return Trigger::Market;
	case 'B': return Trigger::Crossing;
	default: return Trigger::None;
	}
}
}
