#include "presentation/meadow.hpp"
#include <engine/render_headless.hpp>
#include <iostream>
#include <stdexcept>

using namespace reborn::field;
using reborn::presentation::compose;
using namespace engine::render;

void check(bool ok, const char* message) {
	if (!ok) throw std::runtime_error(message);
}

int main() {
	Meadow meadow;
	auto scene = compose(meadow, 384, 216);
	check(scene.camera.x == 80 && scene.camera.y == 100, "spawn camera");
	Framebuffer frame(384, 216);
	frame.clear(scene.background);
	frame.draw(scene.draws, scene.camera);
	std::cerr << "spawn " << frame_hash(frame) << '\n';
	check(frame_hash(frame) == 11218150739849205064ull, "spawn golden");

	for (int i = 0; i < 2; ++i) check(meadow.walk(Direction::West) == Trigger::None, "early market");
	check(meadow.walk(Direction::West) == Trigger::Market, "market trigger");
	check(meadow.walk(Direction::North) == Trigger::None && meadow.player == Cell{5,6}, "keeper blocks");
	check(compose(meadow, 384, 216).camera.x == 0, "left clamp");
	for (int i = 0; i < 12; ++i) check(meadow.walk(Direction::East) == Trigger::None, "early crossing");
	meadow.walk(Direction::South);
	check(meadow.player == Cell{17,6}, "water blocks");
	check(meadow.walk(Direction::East) == Trigger::Crossing, "crossing trigger");
	scene = compose(meadow, 384, 216);
	check(scene.camera.x == 400, "camera follows");
	frame.draw(scene.draws, scene.camera);
	std::cerr << "crossing " << frame_hash(frame) << '\n';
	check(frame_hash(frame) == 9730227946682467158ull, "crossing golden");

	Meadow edge{{12,0}};
	edge.walk(Direction::North);
	check(edge.player == Cell{12,0}, "map boundary");
}
