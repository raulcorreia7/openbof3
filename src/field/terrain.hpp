#pragma once

#include "field/meadow.hpp"
#include <cstdint>
#include <array>
#include <string_view>

namespace reborn::field {

inline constexpr std::string_view map[]{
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
inline constexpr int columns = map[0].size();
inline constexpr int rows = std::size(map);
inline constexpr Cell keeper{5, 5};
inline constexpr Cell lookout{18, 5};

inline constexpr auto cells = [] {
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

}
