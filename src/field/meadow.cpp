#include "field/meadow.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace reborn::field {
namespace {
using namespace engine::render;

constexpr std::string_view map[]{
	"~~~~~~~~~~....*......~~~~~~~",
	"~~~.*..~~~..*.....*...~~~..~",
	"~..*....~~......*......~...~",
	"~......*....*...~~~~..*....~",
	"~.*.......*.....~~~~~....*.~",
	"~....*.....*....~~=~....*..~",
	"~...=M============B======..~",
	"~...=....*......~~~...*.=..~",
	"~.*.=..*....*...~~~~....=..~",
	"~...=======....~~~~....*=..~",
	"~.....*...=..*..~~~.....=..~",
	"~..*......===============..~",
	"~~~...*.....*.....*...*...~~",
	"~~~~~~~~.....*.......~~~~~~~",
};
constexpr int columns = map[0].size();
constexpr int rows = std::size(map);
constexpr int tile = 32;
constexpr Cell keeper{5, 5};
constexpr Cell lookout{18, 5};

constexpr auto cells = [] {
	std::array<std::uint16_t, columns * rows> ids{};
	for (int y = 0; y < rows; ++y) {
		if (map[y].size() != columns) throw "Uneven row";
		for (int x = 0; x < columns; ++x) {
			const auto code = std::string_view("~.*=MB").find(map[y][x]);
			if (code == std::string_view::npos) throw "Unknown tile";
			ids[y * columns + x] = code;
		}
	}
	return ids;
}();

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
				if (id > 3 && std::abs(x - 16) + std::abs(y - 16) < 12)
					pixel = id == 4 ? Color{186, 72, 81} : Color{87, 67, 125};
			}
		}
	}
	return pixels;
}

constexpr std::array terrain{ground(0), ground(1), ground(2), ground(3), ground(4), ground(5)};
const Texture tiles[]{
	{tile, tile, terrain[0]}, {tile, tile, terrain[1]}, {tile, tile, terrain[2]},
	{tile, tile, terrain[3]}, {tile, tile, terrain[4]}, {tile, tile, terrain[5]},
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

Scene compose(const Meadow& area, int width, int height) {
	Scene scene;
	scene.camera.x = origin(area.player.x * tile + tile / 2, columns * tile, width);
	scene.camera.y = origin(area.player.y * tile + tile / 2, rows * tile, height);
	scene.draws.push_back({0, 0, 0, 0, TileLayer{columns, rows, tiles, cells}});
	auto actor = [&](Cell cell, const Palette& palette) {
		const int feet = cell.y * tile + 27;
		const int center = cell.x * tile + tile / 2;
		scene.draws.push_back({1, feet, center - 11, feet - 30, Sprite{{11, 15, cloak, palette}, 2}});
	};
	actor(keeper, lake);
	actor(lookout, dusk);
	actor(area.player, amber);
	return scene;
}
}
