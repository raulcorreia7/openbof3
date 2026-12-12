#pragma once

#include <engine/render.hpp>

namespace reborn::field {
struct Cell {
	int x, y;
	bool operator==(const Cell&) const = default;
};

enum class Direction { North, South, East, West };
enum class Trigger { None, Market, Crossing };

struct Meadow {
	Cell player{8, 6};
	Trigger walk(Direction direction);
};

struct Scene {
	engine::render::Camera camera;
	std::vector<engine::render::Draw> draws;
	engine::render::Color background{17, 43, 61};
};

Scene compose(const Meadow&, int width, int height);
}
