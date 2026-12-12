#include "presentation/meadow.hpp"

#include <stdexcept>

using namespace reborn::presentation;
using namespace reborn::field;
using namespace std::chrono_literals;

void check(bool ok, const char* message) {
	if (!ok) throw std::runtime_error(message);
}

int main() {
	auto classic = viewport({1, false}, 1920, 1080);
	auto wide = viewport({1}, 1920, 1080);
	auto ultra = viewport({2}, 2560, 1080);
	check(classic.width == 384 && wide.width == 512 && wide.height == 288, "viewport policy");
	check(viewport({}, 9, 16).width == 768 && viewport({}, 4, 3).width == 768, "portrait fallback");
	check(ultra.width == 1364 && ultra.safe.x == 194 && ultra.safe.width == 976, "ultrawide safe");
	check(ultra.safe.y == 24 && ultra.safe.height == 528, "safe height");
	for (int scale : {0, 4}) {
		try {
			viewport({scale}, 16, 9);
			throw std::runtime_error("invalid scale accepted");
		} catch (const std::invalid_argument&) {}
	}

	Meadow area;
	const auto from = area.player;
	area.walk(Direction::East);
	const auto start = sample(from, area, wide, 0ms, false);
	const auto end = sample(from, area, wide, 0ms, true);
	check(end.camera.x - start.camera.x == 32, "reduced motion snaps to current");
	check(sample(from, area, classic, 0ms, false).camera.x == start.camera.x + 64, "more world visible");
	for (int ms = 0; ms <= 100; ms += 8) {
		const auto frame = sample(from, area, wide, 1ms * ms, false);
		check(frame.camera.x == start.camera.x + 32 * ms / 100, "camera interpolation");
		check(frame.draws.back().x - frame.camera.x == 245, "actor anchored");
	}
	check(area.player == Cell{9,6}, "sampling mutated simulation");
	const auto scaled = sample(from, area, viewport({3}, 16, 9), 100ms, false);
	check(scaled.camera.x == end.camera.x * 3 && scaled.draws.back().x == end.draws.back().x * 3,
	      "scaled projection");
	check(std::get<engine::render::TileLayer>(scaled.draws.front().content).tiles[0].width() == 96,
	      "scaled ground");
}
