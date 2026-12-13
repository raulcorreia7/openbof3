#include "presentation/meadow.hpp"
#include "field/terrain.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace reborn::presentation {
using namespace field;
namespace {
using namespace engine::render;
constexpr int tile = 32;

// std::abs is not constexpr under every standard library.
constexpr int gap(int a, int b) { return a > b ? a - b : b - a; }

constexpr auto ground(int id) {
	std::array<Color, tile * tile> pixels{};
	for (int y = 0; y < tile; ++y) {
		for (int x = 0; x < tile; ++x) {
			auto& pixel = pixels[y * tile + x];
			const int grain = (13 * x + 17 * y + x * y) % 53;
			if (id == 0) {
				pixel = (y == 8 && x < 11) || (y == 22 && x > 17)
					? Color{112, 203, 198} : Color{35, 108, 139};
			} else if (id < 3) {
				pixel = grain < 4 ? Color{113, 181, 108} : Color{67, 144, 105};
				if (id == 2 && (x - 15) * (x - 15) + (y - 14) * (y - 14) < 20)
					pixel = {254, 211, 132};
			} else {
				pixel = grain < 5 ? Color{196, 146, 97} : Color{232, 188, 130};
				if (id > 3 && gap(x, 16) + gap(y, 16) < 12)
					pixel = id == 4 ? Color{186, 72, 81} : Color{87, 67, 125};
			}
		}
	}
	return pixels;
}

constexpr std::array terrain{ground(0), ground(1), ground(2), ground(3), ground(4), ground(5)};
struct Terrain {
	std::array<std::vector<Color>, terrain.size()> pixels;
	std::vector<Texture> textures;

	explicit Terrain(int scale) {
		const int edge = tile * scale;
		for (std::size_t i = 0; i < terrain.size(); ++i) {
			pixels[i].reserve(edge * edge);
			for (int y = 0; y < edge; ++y)
				for (int x = 0; x < edge; ++x)
					pixels[i].push_back(terrain[i][(y / scale) * tile + x / scale]);
			textures.emplace_back(edge, edge, pixels[i]);
		}
	}
};

constexpr auto cloak = [] {
	constexpr std::string_view rows[]{
		"00001110000", "00012231000", "00122333100", "01223333310",
		"12222222221", "01144444110", "00141414100", "00144444100",
		"01255555210", "12533333521", "12333333321", "12233333221",
		"01122222110", "00110111000", "00110001100",
	};
	std::array<std::uint8_t, 11 * 15> indices{};
	int i = 0;
	for (auto line : rows)
		for (char key : line) indices[i++] = key - '0';
	return indices;
}();
using Palette = std::array<Color, 6>;
constexpr Palette amber{{{0,0,0,0}, {36,32,55}, {182,65,56}, {252,126,69}, {255,216,157}, {255,244,187}}};
constexpr Palette lake{{{0,0,0,0}, {36,32,55}, {36,67,111}, {84,185,192}, {225,163,125}, {255,244,187}}};
constexpr Palette dusk{{{0,0,0,0}, {36,32,55}, {80,53,117}, {175,115,184}, {255,216,157}, {255,244,187}}};

int origin(int focus, int extent, int viewport) {
	if (extent <= viewport) return (extent - viewport) / 2;
	return std::clamp(focus - viewport / 2, 0, extent - viewport);
}
}

engine::render::Sprite figure(Figure id, int scale) {
	const auto& palette = id == Figure::Traveler ? amber : id == Figure::Keeper ? lake : dusk;
	return {{11, 15, cloak, palette}, scale};
}

Scene sample(Cell previous, const Meadow& current, const Viewport& view,
             std::chrono::nanoseconds elapsed, bool reduced_motion) {
	const int scale = view.scale;
	if (scale < 1 || scale > 3) throw std::invalid_argument("Invalid resolution scale");
	static const Terrain grounds[]{Terrain(1), Terrain(2), Terrain(3)};
	const int edge = tile * scale;
	const auto interval = std::chrono::duration_cast<std::chrono::nanoseconds>(step_time);
	const auto progress = reduced_motion ? interval : std::clamp(elapsed, elapsed.zero(), interval);
	auto interpolate = [&](int from, int to) {
		return from * edge + int((to - from) * edge * progress.count() / interval.count());
	};
	const int x = interpolate(previous.x, current.player.x);
	const int y = interpolate(previous.y, current.player.y);

	Scene scene;
	scene.camera.x = origin(x + edge / 2, columns * edge, view.width);
	scene.camera.y = origin(y + edge / 2, rows * edge, view.height);
	scene.draws.push_back({0, 0, 0, 0, TileLayer{columns, rows, grounds[scale - 1].textures, cells}});
	auto actor = [&](int left, int top, Figure id) {
		const int feet = top + 27 * scale;
		scene.draws.push_back({1, feet, left + 5 * scale, feet - 30 * scale,
		                       figure(id, 2 * scale)});
	};
	actor(keeper.x * edge, keeper.y * edge, Figure::Keeper);
	actor(lookout.x * edge, lookout.y * edge, Figure::Lookout);
	actor(x, y, Figure::Traveler);
	return scene;
}

Scene compose(const Meadow& area, int width, int height) {
	return sample(area.player, area, {width, height, 1, {}}, step_time, true);
}
}
