#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace reborn::ui {
namespace {

constexpr int left = 48;
constexpr int right = 1232;
constexpr int top = 130;
constexpr int bottom = 468;
constexpr int ground = 392;
constexpr int foot = 431;
constexpr int shop_x = 426;
constexpr int foe_x = 1062;

using Color = unsigned;

struct Point {
	int x;
	int y;
};

enum class Biome { Night, Tide, Brass, Afterlight };

struct Scene {
	engine::Canvas& canvas;
	const std::array<unsigned, 4>& palette;
	unsigned frame;
	std::uint32_t seed;
	bool detailed;

	void box(int x, int y, int width, int height, Color color) const {
		const int x0 = std::max(x, left);
		const int y0 = std::max(y, top);
		const int x1 = std::min(x + width, right);
		const int y1 = std::min(y + height, bottom);
		if (x0 < x1 && y0 < y1) {
			canvas.rect(x0, y0, x1 - x0, y1 - y0, color);
		}
	}
};

constexpr Color blend(Color low, Color high, unsigned amount) {
	Color color = 0;
	for (unsigned shift : {0u, 8u, 16u}) {
		const unsigned a = (low >> shift) & 255;
		const unsigned b = (high >> shift) & 255;
		color |= ((a * (256 - amount) + b * amount) / 256) << shift;
	}
	return color;
}

std::uint32_t noise(std::uint32_t value) {
	value ^= value >> 16;
	value *= 0x7feb352du;
	value ^= value >> 15;
	value *= 0x846ca68bu;
	return value ^ (value >> 16);
}

int variation(const Scene& scene, int index, int range) {
	return static_cast<int>(noise(scene.seed + static_cast<unsigned>(index)) % static_cast<unsigned>(range));
}

void gradient(const Scene& scene, Color first, Color last) {
	for (int y = top; y < ground; y += 6) {
		const auto amount = static_cast<unsigned>((y - top) * 256 / (ground - top));
		scene.box(left, y, right - left, 6, blend(first, last, amount));
	}
}

void shape(const Scene& scene, std::initializer_list<Point> vertices, Color color, int pixel = 3) {
	constexpr std::size_t edge_limit = 12;
	if (vertices.size() < 3 || vertices.size() > edge_limit) {
		return;
	}
	int y0 = bottom;
	int y1 = top;
	for (Point point : vertices) {
		y0 = std::min(y0, point.y);
		y1 = std::max(y1, point.y);
	}
	for (int y = std::max(y0, top); y < std::min(y1, bottom); y += pixel) {
		std::array<int, edge_limit> edges{};
		int count = 0;
		Point previous = *(vertices.end() - 1);
		for (Point next : vertices) {
			const Point start = previous;
			previous = next;
			if ((start.y > y) == (next.y > y)) {
				continue;
			}
			const int edge = start.x + (next.x - start.x) * (y - start.y) / (next.y - start.y);
			int position = count++;
			while (position > 0 && edges[position - 1] > edge) {
				edges[position] = edges[position - 1];
				--position;
			}
			edges[position] = edge;
		}
		for (int i = 0; i + 1 < count; i += 2) {
			scene.box(edges[i], y, edges[i + 1] - edges[i], std::min(pixel, y1 - y), color);
		}
	}
}

void ellipse(const Scene& scene, int x, int y, int rx, int ry, Color color, int pixel = 3) {
	for (int row = -ry + 1; row < ry; row += pixel) {
		const double fraction = static_cast<double>(row) / ry;
		const int width = static_cast<int>(rx * std::sqrt(1.0 - fraction * fraction));
		scene.box(x - width, y + row, 2 * width, pixel, color);
	}
}

void star(const Scene& scene, int x, int y, int radius, Color color) {
	scene.box(x - radius, y, 2 * radius + 1, 2, color);
	scene.box(x, y - radius, 2, 2 * radius + 1, color);
}

void night(const Scene& scene) {
	const Color skyline = blend(0x261e48, scene.palette[1], 70);
	const Color lights = blend(0xef618b, scene.palette[3], 90);
	const Color cyan = blend(0x65d4d8, scene.palette[2], 75);
	gradient(scene, blend(0x101329, scene.palette[0], 95), blend(0x70416f, scene.palette[1], 65));

	ellipse(scene, 883, 223, 88, 82, 0x684568, 4);
	ellipse(scene, 883, 223, 79, 74, 0xbd738b);
	ellipse(scene, 881, 217, 70, 65, 0xffc4a4);
	for (int i = 0; i < 10; ++i) {
		const int x = 817 + variation(scene, 10 + i, 115);
		const int y = 172 + variation(scene, 20 + i, 92);
		scene.box(x, y, 11 + variation(scene, 30 + i, 20), 3, 0xe9a297);
	}
	for (int i = 0; i < 14; ++i) {
		const int x = 61 + variation(scene, 40 + i, 1170);
		const int y = 142 + variation(scene, 54 + i, 148);
		const Color mist = blend(0x785079, scene.palette[1], 60);
		scene.box(x, y, 44 + variation(scene, 68 + i, 148), 3, mist);
		scene.box(x + 24, y + 3, 34, 3, mist);
	}
	for (int x = left - 12, i = 0; x < right; x += 39, ++i) {
		const int y = 260 + variation(scene, 100 + i, 75);
		const int width = 32 + variation(scene, 138 + i, 24);
		scene.box(x, y, width, ground - y, skyline);
		scene.box(x + 6, y - 5, width - 12, 5, skyline);
		if (i % 3 == 0) {
			scene.box(x + 12, y - 20, 2, 17, skyline);
			scene.box(x + 11, y - 21, 4, 3, lights);
		}
		for (int row = y + 12; row < ground; row += 15) {
			const Color window = variation(scene, row + x * 3, 5) == 0 ? 0x8a617d : 0x3e3156;
			scene.box(x + 6, row, 5, 6, window);
			scene.box(x + 17, row, 9, 3, window);
		}
	}
	for (int x : {151, 506, 683, 1152}) {
		const int y = 287 + variation(scene, x, 18);
		scene.box(x - 24, y, 48, 23, 0x25213d);
		scene.box(x - 27, y + 3, 54, 4, 0x604263);
		scene.box(x - 20, y + 8, 39, 3, 0x473454);
		scene.box(x - 22, y + 23, 5, 33, 0x25213d);
		scene.box(x + 16, y + 23, 5, 33, 0x25213d);
	}
	for (int x = left - 22, i = 0; x < right; x += 122, ++i) {
		const int y = 316 + variation(scene, 200 + i, 40);
		const int peak = x + 24 + variation(scene, 214 + i, 24);
		shape(scene, {{x, y + 13}, {peak, y - 30}, {x + 107, y + 13}, {x + 107, ground}, {x, ground}}, 0x151b36, 4);
		shape(scene, {{x + 4, y + 12}, {peak, y - 30}, {x + 107, y + 12}, {x + 92, y + 13}, {peak, y - 19}, {x + 13, y + 13}}, 0x292c50);
		scene.box(x + 15, y + 18, 83, 4, 0x202645);
		scene.box(x + 20, y + 26, 19, 17, 0x2d314f);
		scene.box(x + 23, y + 29, 13, 11, i % 3 == 0 ? 0x865779 : 0x212744);
		scene.box(x + 29, y + 27, 2, 15, 0x1b223c);
		if (i % 2 == 0) {
			scene.box(x + 72, y + 22, 24, 22, 0x322143);
			scene.box(x + 76, y + 25, 16, 3, lights);
			scene.box(x + 82, y + 32, 10, 4, cyan);
		}
	}
	if (scene.detailed) {
		for (int i = 0; i < 22; ++i) {
			const int x = left + variation(scene, 250 + i, right - left);
			const int y = 145 + variation(scene, 274 + i, 95);
			const bool bright = (scene.frame / 14 + static_cast<unsigned>(i)) % 11 == 0;
			scene.box(x, y, bright ? 3 : 2, 2, bright ? 0xffcad9 : 0x976f9d);
		}
	}
}

void jellyfish(const Scene& scene, int x, int y, int size) {
	ellipse(scene, x, y, size, size / 2, 0x4ab7c0, 3);
	ellipse(scene, x - 2, y - 3, size - 4, size / 3, 0x84ccd1, 3);
	scene.box(x - size, y, size * 2, 4, 0x24758f);
	for (int i = -2; i <= 2; ++i) {
		const int sway = static_cast<int>((scene.frame / 8 + static_cast<unsigned>(i + 2)) % 5);
		scene.box(x + i * (size / 3), y + 4, 3, size / 2, 0x59aebb);
		scene.box(x + i * (size / 3) + sway - 2, y + 4 + size / 2, 2, size / 3, 0x407f9f);
	}
}

void tide(const Scene& scene) {
	gradient(scene, blend(0x276d86, scene.palette[1], 80), blend(0x092b45, scene.palette[0], 85));
	for (int i = 0; i < 13; ++i) {
		const int x = left + i * 95 + variation(scene, 304 + i, 46);
		const int width = 14 + i % 4 * 12;
		const int end = 266 + variation(scene, 571 + i, 51);
		shape(scene, {{x, top}, {x + width, top}, {x + 118, end}, {x + 50, end - 43}}, 0x2c6e83, 5);
		if (i % 3 == 1) {
			shape(scene, {{x + 6, top}, {x + width - 7, top}, {x + 107, end - 15}, {x + 65, end - 40}}, 0x398195, 4);
		}
		scene.box(x - 9, top + i % 4 * 6, 73, 3, 0x72aabb);
	}
	for (int x = left - 20, i = 0; x < right; x += 102, ++i) {
		const int y = 300 + variation(scene, 320 + i, 45);
		shape(scene, {{x - 37, ground}, {x, y + 14}, {x + 22, y - 22}, {x + 56, y + 28}, {x + 69, ground}}, 0x15495b, 5);
		shape(scene, {{x - 3, ground}, {x + 37, y + 27}, {x + 56, y + 28}, {x + 69, ground}}, 0x12374f, 4);
	}
	const Color glass = blend(0x18526b, scene.palette[1], 44);
	for (int x : {213, 768, 901}) {
		const int radius = x == 768 ? 123 : 86;
		for (int offset = -radius; offset <= radius; offset += 5) {
			const double fraction = static_cast<double>(offset) / radius;
			const int height = static_cast<int>(radius * 1.12 * std::sqrt(1.0 - fraction * fraction));
			const int y = 372 - height;
			const bool rib = (offset + radius) % 25 == 0;
			scene.box(x + offset, y, 5, ground - y, rib ? 0x3a8396 : glass);
			scene.box(x + offset, y, 5, 4, 0x73c0bf);
			scene.box(x + offset, 363 - height / 3, 5, 3, 0x43899a);
		}
		scene.box(x - radius, 374, 2 * radius, 5, 0x3b889b);
	}
	for (int i = 0; i < 6; ++i) {
		const int bob = static_cast<int>((scene.frame / 10 + static_cast<unsigned>(i * 3)) % 14);
		jellyfish(scene, 102 + variation(scene, 335 + i, 1050), 194 + variation(scene, 344 + i, 47) + std::abs(bob - 7), 12 + variation(scene, 351 + i, 14));
	}
	if (scene.detailed) {
		for (int i = 0; i < 18; ++i) {
			const int drift = static_cast<int>((scene.frame / 9) % 70);
			const int x = 70 + i / 6 * 384 + variation(scene, 990 + i, 88) + drift;
			const int y = 234 + i / 6 * 18 + variation(scene, 1010 + i, 35);
			scene.box(x, y, 9, 3, 0x5c9ca3);
			scene.box(x + 2, y - 2, 5, 2, 0x5c9ca3);
			scene.box(x - 2, y - 1, 2, 5, 0x377e96);
		}
		for (int i = 0; i < 28; ++i) {
			const int x = 65 + variation(scene, 370 + i, 1158);
			const int rise = static_cast<int>((scene.frame / 3 + static_cast<unsigned>(i * 19)) % 228);
			const int y = 379 - rise;
			scene.box(x, y, 4, 2, 0x82c9ca);
			scene.box(x + 3, y + 2, 2, 3, 0x407d99);
		}
	}
}

void gear(const Scene& scene, int x, int y, int radius, Color rim, Color face, Color hole) {
	const int tooth = std::max(3, radius / 3);
	const int diagonal = radius * 2 / 3;
	for (Point point : {Point{-radius, 0}, Point{radius, 0}, Point{0, -radius}, Point{0, radius},
	                    Point{-diagonal, -diagonal}, Point{diagonal, diagonal},
	                    Point{-diagonal, diagonal}, Point{diagonal, -diagonal}}) {
		scene.box(x + point.x - tooth / 2, y + point.y - tooth / 2, tooth, tooth, rim);
	}
	ellipse(scene, x, y, radius, radius, rim);
	ellipse(scene, x - 1, y - 1, radius - 4, radius - 4, face);
	const int hub = std::max(2, radius / 4);
	scene.box(x - hub, y - hub, hub * 2, hub * 2, hole);
}

void brass(const Scene& scene) {
	const Color leafy = blend(0x5d805b, scene.palette[1], 64);
	const Color leaf_light = 0x879a68;
	gradient(scene, blend(0x607e86, scene.palette[1], 58), blend(0xf2bc87, scene.palette[3], 48));
	ellipse(scene, 936, 207, 86, 85, 0xdcb992, 5);
	ellipse(scene, 936, 207, 60, 59, 0xffe6aa, 4);
	for (int i = 0; i < 14; ++i) {
		const int x = 58 + variation(scene, 420 + i, 1130);
		const int y = 161 + variation(scene, 441 + i, 102);
		scene.box(x, y, 44 + variation(scene, 461 + i, 104), 4, 0xc3b091);
		scene.box(x + 19, y - 4, 47, 4, 0xd5bd99);
	}
	for (int x = left - 58, i = 0; x < right; x += 146, ++i) {
		const int y = 278 + variation(scene, 490 + i, 32);
		shape(scene, {{x, ground}, {x + 28, y + 28}, {x + 79, y}, {x + 118, y + 18}, {x + 176, ground}}, 0x8e9878, 5);
	}
	constexpr int greenhouse = 750;
	shape(scene, {{greenhouse - 146, 338}, {greenhouse - 92, 281}, {greenhouse, 245}, {greenhouse + 92, 281},
	              {greenhouse + 146, 338}, {greenhouse + 146, ground}, {greenhouse - 146, ground}}, 0x588477);
	for (int x = -139; x < 142; x += 8) {
		const int y = 245 + std::abs(x) / 3 + std::max(0, std::abs(x) - 70) * 2 / 3;
		const Color pane = ((x + 139) / 8) % 3 == 0 ? 0x81a087 : 0x77a08a;
		scene.box(greenhouse + x, y, 7, ground - y, pane);
		scene.box(greenhouse + x, y, 8, 4, 0xe2be81);
	}
	for (int x : {-142, -91, -45, 0, 45, 91, 137}) {
		const int y = 245 + std::abs(x) / 3 + std::max(0, std::abs(x) - 70) * 2 / 3;
		scene.box(greenhouse + x, y, 4, ground - y, 0x94744d);
	}
	scene.box(greenhouse - 146, 337, 292, 5, 0xbc985f);
	gear(scene, greenhouse, 279, 23, 0xbc8249, 0xe2ba75, 0x6f674f);
	for (int x : {111, 252, 520, 964, 1196}) {
		const int y = 295 + variation(scene, x, 38);
		scene.box(x - 7, y, 15, ground - y, 0x765d46);
		scene.box(x - 4, y, 5, ground - y, 0xab8453);
		shape(scene, {{x - 62, y + 15}, {x - 51, y - 14}, {x - 14, y - 36}, {x + 21, y - 30},
		              {x + 58, y - 11}, {x + 62, y + 15}, {x + 37, y + 27}, {x - 30, y + 28}}, leafy);
		shape(scene, {{x - 50, y + 1}, {x - 47, y - 12}, {x - 12, y - 31}, {x + 20, y - 27},
		              {x + 42, y - 15}, {x + 6, y - 12}, {x - 26, y + 3}}, leaf_light);
		for (int i = 0; i < 3; ++i) {
			gear(scene, x - 33 + i * 32, y - variation(scene, x + i, 13), 9 + i * 2, 0xa97749, 0xe1b76e, 0x785b4a);
		}
		for (int i = 0; i < 3; ++i) {
			const int bush_x = x - 45 + i * 27;
			const int bush_y = 389 - variation(scene, x + 510 + i, 12);
			ellipse(scene, bush_x, bush_y, 24, 9, 0x627254);
			scene.box(bush_x - 8, bush_y - 6, 11, 3, 0x859064);
		}
	}
	if (scene.detailed) {
		for (int i = 0; i < 21; ++i) {
			const int drift = static_cast<int>((scene.frame / 4 + static_cast<unsigned>(i * 27)) % 63);
			scene.box(65 + variation(scene, 512 + i, 1100) + drift, 235 + variation(scene, 531 + i, 140), 4, 3, 0xf0cd91);
		}
	}
}

void afterlight(const Scene& scene) {
	gradient(scene, blend(0x101627, scene.palette[0], 75), blend(0x464373, scene.palette[1], 65));
	for (int i = 0; i < 47; ++i) {
		const int x = left + i * 23;
		const int y = 190 + (i - 11) * (i - 11) / 10 + variation(scene, 1080 + i, 16);
		const int length = 20 + variation(scene, 1146 + i, 82);
		const Color band = blend(0x29304d, scene.palette[1], 42);
		scene.box(x, y, length, 3, band);
		scene.box(x + 14, y + 6, length / 2, 3, 0x37385b);
	}
	const int count = scene.detailed ? 64 : 27;
	for (int i = 0; i < count; ++i) {
		const int x = 59 + variation(scene, 580 + i, 1167);
		const int y = 138 + variation(scene, 658 + i, 230);
		const int radius = i % 9 == 0 ? 5 : 1;
		const Color color = i % 9 == 0 ? 0xddcef2 : 0x927dac;
		star(scene, x, y, radius, color);
	}
	ellipse(scene, 871, 248, 140, 113, 0x494869, 4);
	ellipse(scene, 871, 247, 132, 105, 0x8d79b5, 4);
	ellipse(scene, 854, 233, 110, 82, 0xb09dcc, 4);
	for (int i = 0; i < 10; ++i) {
		const int y = 199 + i * 11;
		const int width = 64 + variation(scene, 729 + i, 111);
		scene.box(842 - width / 2 + i * 4, y, width, 4, i < 6 ? 0xbfadda : 0x7867a9);
	}
	for (int x = -223; x < 225; x += 5) {
		if (std::abs(x) < 121 && x > 0) {
			continue;
		}
		const int y = 265 - x / 5 + (223 * 223 - x * x) / 1460;
		scene.box(874 + x, y, 5, 3, 0xd3c0e0);
		scene.box(874 + x, y - 7, 5, 3, 0x756793);
	}
	for (int x = left - 22, i = 0; x < right; x += 133, ++i) {
		const int y = 331 + variation(scene, 746 + i, 36);
		const int lift = 29 + variation(scene, 762 + i, 66);
		const Color edge = blend(0x9f83bd, scene.palette[2], 60);
		shape(scene, {{x, y}, {x + 73, y - 12}, {x + 120, y + 1}, {x + 83, y + 23}, {x + 49, y + 35}}, 0x272846);
		shape(scene, {{x, y}, {x + 73, y - 12}, {x + 120, y + 1}, {x + 74, y + 11}}, 0x64608b);
		shape(scene, {{x + 48, y - 4}, {x + 60, y - lift}, {x + 78, y - lift - 9}, {x + 91, y - 8}}, 0x3f4168, 4);
		shape(scene, {{x + 70, y - 5}, {x + 78, y - lift - 9}, {x + 91, y - 8}}, edge, 4);
		scene.box(x + 27, y + 3, 32, 3, edge);
	}
	if (scene.detailed) {
		for (int i = 0; i < 12; ++i) {
			const int x = 87 + variation(scene, 790 + i, 1100);
			const int hover = static_cast<int>((scene.frame / 9 + static_cast<unsigned>(i * 3)) % 16);
			const int y = 270 + variation(scene, 820 + i, 112) + std::abs(hover - 8);
			star(scene, x, y, 2, 0xf3dcab);
		}
	}
}

struct Surface {
	Color base;
	Color upper;
	Color shadow;
	Color seam;
	Color inset;
	Color light;
};

constexpr Surface night_surface{0x202741, 0x4d526f, 0x11182d, 0x323d59, 0x1b223a, 0x997bb2};
constexpr Surface tide_surface{0x1b5265, 0x5298a2, 0x123147, 0x266b81, 0x246079, 0x77d0ca};
constexpr Surface brass_surface{0x6b5647, 0xa78759, 0x433d3a, 0x806951, 0x594a42, 0xdab479};
constexpr Surface star_surface{0x3a355c, 0x8271ab, 0x25223e, 0x514976, 0x322e50, 0xa49ad2};

int tile_center(int position) {
	return 108 + 106 * position;
}

void walkway(const Scene& scene, const Surface& surface, Biome biome) {
	scene.box(left, ground, right - left, bottom - ground, surface.base);
	scene.box(left, ground, right - left, 5, surface.upper);
	scene.box(left, 399, right - left, 3, surface.shadow);
	scene.box(left, 437, right - left, 4, surface.upper);
	scene.box(left, 441, right - left, 7, surface.shadow);
	scene.box(left, 462, right - left, 6, surface.shadow);
	for (int i = 0; i < 11; ++i) {
		const int center = tile_center(i);
		scene.box(center - 52, 402, 3, 35, surface.shadow);
		scene.box(center - 49, 405, 97, 2, surface.seam);
		scene.box(center - 44, 413, 88, 18, surface.inset);
		scene.box(center - 49, 432, 7, 3, surface.light);
		scene.box(center + 42, 432, 7, 3, surface.light);
		scene.box(center - 42, 447, 83, 2, surface.seam);
		scene.box(center - 47, 450, 94, 7, surface.inset);
		switch (biome) {
		case Biome::Night:
			scene.box(center - 7, 408, 18, 3, surface.upper);
			scene.box(center - 13, 409, 6, 2, surface.seam);
			break;
		case Biome::Tide: {
			const auto shimmer = static_cast<int>((scene.frame / 9 + static_cast<unsigned>(i * 3)) % 33);
			shape(scene, {{center + shimmer - 30, 413}, {center + shimmer - 20, 413}, {center + shimmer - 39, 431},
			              {center + shimmer - 44, 431}}, 0x327486, 3);
			break;
		}
		case Biome::Brass:
			scene.box(center - 34 + i % 4 * 7, 413, 36, 4, surface.base);
			scene.box(center - 6 - i % 5 * 4, 424, 44, 5, surface.seam);
			break;
		case Biome::Afterlight:
			shape(scene, {{center - 51, 441}, {center - 43, 441}, {center - 46, 462},
			              {center - 52, 465}, {center - 57, 457}}, 0x222239, 4);
			scene.box(center + 20, 453, 14, 2, 0x857cb2);
			break;
		}
		const bool luminous = i == 3 || i == 9;
		if (luminous) {
			scene.box(center - 23, 438, 46, 3, scene.palette[3]);
		}
		if (scene.detailed) {
			const int x = center - 32 + variation(scene, 850 + i, 51);
			const int width = 9 + variation(scene, 862 + i, 21);
			scene.box(x, 417, width, 2, surface.seam);
			scene.box(x + 7, 423, width / 2, 2, surface.seam);
		}
	}
	if (biome == Biome::Tide || biome == Biome::Brass) {
		for (int i = 0; i < 27; ++i) {
			const int x = 52 + i * 46 + variation(scene, 877 + i, 18);
			const int height = 6 + variation(scene, 909 + i, 20);
			const int shift = static_cast<int>((scene.frame / 12 + static_cast<unsigned>(i)) % 9) - 4;
			shape(scene, {{x, 468}, {x - shift - 6, 468 - height / 2}, {x + shift, 468 - height}, {x + 5, 468}}, surface.upper, 3);
			scene.box(x + shift, 467 - height, 4, 3, surface.light);
		}
	}
	if (biome == Biome::Night || biome == Biome::Afterlight) {
		for (int i = 0; i < 39; ++i) {
			const auto offset = static_cast<int>((scene.frame / 6) % 29);
			const Color color = (i + offset / 7) % 5 == 0 ? surface.light : surface.seam;
			scene.box(51 + i * 31, 451, 12 + i % 3 * 3, 3, color);
		}
	}
}

void stall(const Scene& scene, Biome biome, const Surface& surface) {
	const int x = shop_x;
	const int y = 342;
	const Color trim = blend(surface.light, scene.palette[2], 80);
	const Color canopy = blend(surface.upper, scene.palette[3], 100);
	const Color dark = surface.shadow;
	scene.box(x - 54, y + 38, 108, 13, dark);
	scene.box(x - 48, y + 3, 96, 43, surface.inset);
	scene.box(x - 44, y + 2, 5, 48, trim);
	scene.box(x + 39, y + 2, 5, 48, trim);
	scene.box(x - 48, y + 29, 96, 6, surface.upper);
	scene.box(x - 35, y + 41, 70, 4, surface.base);
	shape(scene, {{x - 59, y + 1}, {x - 39, y - 21}, {x + 39, y - 21}, {x + 59, y + 1}}, dark);
	shape(scene, {{x - 53, y - 2}, {x - 36, y - 18}, {x + 36, y - 18}, {x + 53, y - 2}}, canopy);
	for (int i = -2; i <= 2; ++i) {
		const int stripe = x + i * 18;
		shape(scene, {{stripe - 5, y - 17}, {stripe + 4, y - 17}, {stripe + 7 + i, y + 1}, {stripe - 6 + i, y + 1}}, trim);
	}
	scene.box(x - 57, y, 114, 5, dark);
	if (biome == Biome::Brass) {
		gear(scene, x, y - 23, 12, 0xab7849, 0xe7be77, 0x655643);
	} else if (biome == Biome::Tide) {
		ellipse(scene, x, y - 16, 21, 21, 0x12374c);
		ellipse(scene, x, y - 16, 16, 16, 0x4b9b9f);
		ellipse(scene, x + 1, y - 16, 12, 12, 0x236277);
		star(scene, x - 1, y - 19, 6, trim);
	} else if (biome == Biome::Afterlight) {
		const int rise = static_cast<int>((scene.frame / 10) % 4);
		const int crystal_y = y - 28 - rise;
		shape(scene, {{x, crystal_y - 15}, {x + 12, crystal_y}, {x, crystal_y + 15},
		              {x - 12, crystal_y}}, dark, 2);
		shape(scene, {{x, crystal_y - 11}, {x + 8, crystal_y}, {x, crystal_y + 10},
		              {x - 8, crystal_y}}, trim, 2);
	} else {
		scene.box(x - 8, y - 30, 16, 17, dark);
		star(scene, x - 1, y - 22, 6, trim);
	}
	for (int i = -1; i <= 1; ++i) {
		const int bottle = x + i * 19;
		const Color glass = i == 0 ? scene.palette[3] : trim;
		scene.box(bottle - 2, y + 13, 5, 7, glass);
		scene.box(bottle - 5, y + 19, 11, 9, glass);
		scene.box(bottle - 3, y + 20, 2, 5, 0xece0db);
	}
}

constexpr std::string_view night_hero[] = {
	"........OOO........", "......OOMMLOO......", ".....OMMLLMAOO.....",
	"....OMMMALLLLOO....", "....OOOOMMMMMMOO...", "......OSFFOF.......",
	"......OSFFFO.......", "......OOSFO....O...", ".....OAMMOO...OWO..",
	"....OAMMMLSO.OWWO..", "...OAMMMLLASOWWO...", "..OASMMMLLAMWWO....",
	"..OASMMMMAOFWO.....", "..OOSMMMAASOO......", "...OSMMMMASO.......",
	"...OOSSSMSSO.......", "....OSSOSSSO.......", "....OSO.OMMO.......",
	"....OSO.OSMO.......", "...OMSO.OSSLO......", "...OOOO.OOOOO......",
};

constexpr std::string_view tide_hero[] = {
	".....OOOOOO........", "....OMMLLLMOO......", "...OMMLLAAALOO.....",
	"...OMMLAWWAALOO....", "...OMSLAAWAAMOO....", "...OMSLAAAAAAAAO...",
	"....OMMLAAAAOOO....", "..OOOSMMOOOOOO.....", ".OMSOOMMLLLLOO.....",
	".OMSOOMMLLMMSO.O...", ".OMSOOMMMLMMSOOSA..", ".OMSOOMMLMMSOOLO...",
	"..OOOOOMMMSOOLO....", "....OSMMSSOLOO.....", "....OSLMMMOOOO.....",
	"....OSMMSSSMO......", "....OSSSOSMMO......", "....OSMO.OMSO......",
	"...OLMMO.OSSLO.....", "..OLLLMO.OSLLLO....", "..OOOOOO.OOOOOO....",
};

constexpr std::string_view brass_hero[] = {
	"......OOOOO........", ".....OMLLMOO.......", "....OMLMLMMO.......",
	"...OMLMMMMO........", "...OOOLMLOOOO......", ".....OSAFFOFO......",
	".....OSOFFFFO......", ".....OOOFLSO.......", "....OAMMAOO...O.O..",
	"...OASMLLMSO..OLO..", "..OAMMMLLMSOSOOLLO.", "..OAMMSMMMSOFLLLO..",
	"...OASSSLMSOWO.....", "...OASSSMMLOO......", "....OSMMSSSO.......",
	"....OASMMMMO.......", "....OSSSOMSO.......", "....OSSO.OMSO......",
	"....OSMO.OMSO......", "...OLSMO.OLSMO.....", "...OOOOO.OOOOO.....",
};

constexpr std::string_view star_hero[] = {
	"........OO.........", ".......OLLO........", "......OLMMLO.......",
	".....OLMMSMLO......", "....OLMSSSMLO......", "....OLMSWWSSO......",
	"....OMSSSSWO.......", "....OOMSSOO....O...", "...OSALLOO....OWO..",
	"..OSAMMMLOO..OWWWO.", "..OSAMMLSMMO..OWO..", ".OSAMMMSASMOOOAO...",
	".OSAMMMSALMSFSO....", "OSAMMSSSAOOO.OSO...", "OSAMMLMSSMO..OSO...",
	"OSAMLMSSMMO..OSO...", ".OSAMAAMMSO..OSO...", "..OAMMSMMMOO.OSO...",
	"...OSMOOSMMO.OSO...", "..OOSMO.OSSLOOSO...", "..OOOOO.OOOOOOOO...",
};

constexpr std::string_view night_foe[] = {
	".....O..........O....", "....OMO.........OMO..", "...OMLO.........OLMO.",
	"...OMMSOOOOOOOOSMMO..", "....OMMLLMLLLMMMOO...", "...OMMLLMMMLLMMMOO...",
	"..OSMMAWMSAWMMMSOO...", "..OSMMWAMMWAMSMMOO...", "..OSSMMSMMMSMMMOO....",
	"...OSMMOOOOOSSSOO....", "..OOMMMOFOFOOSMOO....", ".OOSMLLMMMMMMMMOOO...",
	".OMSMMMLLLMMMSSSMOO..", "OMMMSMMMMMSMSSSSSMO..", "OMLSSMSMMMMSSSSSMMO..",
	"OSSSSMMSSMMMMSSMMO...", ".OSMSSMMMSMSSSOOO....", "..OOOOOMSSOOSMMO.....",
	".....OMMSO...OSSMO...", "....OSMSSO...OSMSSO..", "....OOOOOO...OOOOOO..",
};

constexpr std::string_view tide_foe[] = {
	".........OOOO........", ".......OOMLLLOO......", "......OMMLLWLLOO.....",
	".....OMMLLWWALLLO....", "....OSMMMLLAALLLOO...", "....OSMMMLLLMLMLOO...",
	"....OSMLLMAAMMMSOO...", "...OSSLWMLWWMSSMSO...", "...OSSSMMMAMSMMSOO...",
	"....OSSMSSSSMMMSO....", "...OOMMMMMMMMMMMOO...", "..OSLLLLMLLMLLLLMO...",
	"..OOSMSMSMSMSMSOOO...", "..OSLOSOOOOOLSOSMO...", "..OSLOSLO.OSMSOMSLO..",
	".OSMO.OSLO..OSO.OMO..", ".OSO..OSMO..OSLO.OLO.", "OSMO...OMO...OSO..OO.",
	"OSMO...OSMO..OSSO....", ".OSOO...OSO...OOO....", "..OO.....OO..........",
};

constexpr std::string_view brass_foe[] = {
	"...........O.........", ".......OO..OMO.......", "......OMLO.OLMO......",
	".....OSLLLOMLLO......", "....OSMLLLMMLLOOO....", "....OSMOMMLLMMLSLO...",
	"...OSLWWMMLWWMSLOOO..", "...OSMAWMMLAWMSMSOO..", "...OSMMMMLMMMMSMSOO..",
	"....OSOSOOSOSMMOO....", ".....OSMMMLMMSOO.....", "..OOOSOMMMSMMOOOOO...",
	".OMLLOSMSMSMOSMMLLO..", ".OMLLMLMSSSMMLMMLMO..", "OSMLLMLMMSMMMLMMMLO..",
	"OSMMMSMSMSMSMMSSMO...", ".OOOOSSMMMSMMOOOO....", "....OSMSOOOOSMO......",
	"...OLSMO...OSMMO.....", "..OLMMMO...OSMSLO....", "..OOOOOO...OOOOOO....",
};

constexpr std::string_view star_foe[] = {
	".......O.....O.......", "......OLO...OLO......", ".....OLALO.OLALO.....",
	"....OLASMOOOMSSLO....", "....OLASMMMMMSSLO....", ".....OSMMLLLMSSO.....",
	"......OMLWWWLLO......", ".....OMLWAFAWLOO.....", "....OSMLWFFFWLMSO....",
	"...OSMMLWAAAWLMSLO...", "..OSMSMMLWWWLMMALO...", ".OSMSSMMMMLMMMMAASO..",
	".OSMSSMLLLLLMMMASO...", "..OSMSSMMLMMMSSSO....", "...OSMSMMAMMSSSO.....",
	"....OOSMMAAMSOO......", "......OSMSMOO...O....", "...O...OSSO....OLO...",
	"..OLO...OO......O....", "...O.................", "..........O..........",
};

using Sprite = const std::string_view (&)[21];
using Inks = std::array<Color, 7>;

struct Actors {
	Sprite hero;
	Sprite foe;
	Inks hero_inks;
	Inks foe_inks;
};

constexpr Actors night_actors{
	night_hero, night_foe,
	{0x101324, 0x40344f, 0x696693, 0xa2a5ca, 0xdf506e, 0xf2bcaa, 0xb9fbec},
	{0x17142a, 0x443253, 0x783c63, 0xc85976, 0xf38f8b, 0xeecfba, 0xffe6a1},
};
constexpr Actors tide_actors{
	tide_hero, tide_foe,
	{0x112237, 0x295469, 0x52939f, 0xa0e8df, 0xdab878, 0xd7b5a2, 0xffefd0},
	{0x0b263d, 0x214d6e, 0x477f99, 0x79d8d1, 0xbb83bc, 0xe7dcb6, 0xeeffea},
};
constexpr Actors brass_actors{
	brass_hero, brass_foe,
	{0x292434, 0x534353, 0xb48154, 0xeec283, 0x628f76, 0xeec4ab, 0xfff0a3},
	{0x3e3029, 0x76513f, 0x9a7049, 0xdbab60, 0x87a583, 0xc6ceaa, 0xf4ffcf},
};
constexpr Actors star_actors{
	star_hero, star_foe,
	{0x171829, 0x303255, 0x6563a1, 0xb7a6dd, 0xf19075, 0xdbb694, 0xffe7af},
	{0x191829, 0x39314f, 0x78578a, 0xc1a2e3, 0x8dd4d6, 0xe4ccfe, 0xf2f9fa},
};

void sprite(const Scene& scene, Sprite rows, const Inks& inks, int center, int feet, int scale) {
	constexpr std::string_view keys = "OSMLAFW";
	const int width = static_cast<int>(rows[0].size());
	const int y = feet - 21 * scale;
	const int x = center - width * scale / 2;
	int row = 0;
	for (std::string_view line : rows) {
		const int length = static_cast<int>(line.size());
		int column = 0;
		while (column < length) {
			const char key = line[column];
			int end = column + 1;
			while (end < length && line[end] == key) {
				++end;
			}
			const auto color = keys.find(key);
			if (color != std::string_view::npos) {
				scene.box(x + column * scale, y + row * scale, (end - column) * scale, scale, inks[color]);
			}
			column = end;
		}
		++row;
	}
}

void actors(const Scene& scene, const Actors& art, const State& state, Biome biome, const Surface& surface) {
	const bool confrontation = state.phase == Phase::Battle || state.phase == Phase::Choice;
	const bool opponent_present = confrontation || state.phase == Phase::Field || state.phase == Phase::Shop;
	const int hero_x = confrontation ? tile_center(7) : tile_center(std::clamp(state.x, 0, 10));
	const int hero_bob = scene.frame / 22 % 2 == 0 ? 1 : 0;
	const int foe_bob = scene.frame / 18 % 2 == 0 ? 2 : 0;
	if (opponent_present) {
		const int rise = biome == Biome::Afterlight ? 18 : biome == Biome::Tide ? 9 : 0;
		ellipse(scene, foe_x, foot + 1, 34, 6, surface.shadow, 2);
		sprite(scene, art.foe, art.foe_inks, foe_x, foot - rise - foe_bob, 4);
	}
	ellipse(scene, hero_x, foot + 1, 28, 5, surface.shadow, 2);
	sprite(scene, art.hero, art.hero_inks, hero_x, foot - hero_bob, 4);
	if (scene.detailed && confrontation) {
		const int pulse = static_cast<int>((scene.frame / 8) % 4);
		star(scene, hero_x + 25, foot - 58 - pulse * 2, 4, art.hero_inks.back());
		star(scene, foe_x - 35, foot - 48 - (3 - pulse) * 2, 3, art.foe_inks.back());
	}
}

void stage(const Scene& scene, const State& state, Biome biome, const Surface& surface, const Actors& art) {
	walkway(scene, surface, biome);
	stall(scene, biome, surface);
	actors(scene, art, state, biome, surface);
}

void draw_crest(const Scene& scene, const Crest& crest) {
	constexpr int x = left + 30;
	constexpr int y = top + 23;
	constexpr int pixel = 3;
	constexpr int size = Crest::extent * pixel;
	const Color border = blend(scene.palette[0], scene.palette[2], 86);
	const Color plate = blend(scene.palette[0], scene.palette[1], 68);
	scene.box(x - 5, y - 2, size + 10, size + 4, border);
	scene.box(x - 2, y - 5, size + 4, size + 10, border);
	scene.box(x - 3, y - 3, size + 6, size + 6, plate);
	for (int row = 0; row < Crest::extent; ++row) {
		for (int column = 0; column < Crest::extent; ++column) {
			const auto ink = crest.pixels[row][column];
			if (ink < scene.palette.size()) {
				scene.box(x + column * pixel, y + row * pixel, pixel, pixel, scene.palette[ink]);
			}
		}
	}
}

}

void draw_scene(engine::Canvas& canvas, const content::data::Campaign& campaign, const State& state,
                unsigned frame, bool detailed, const Crest* crest) {
	const Scene scene{canvas, campaign.palette, frame, noise(static_cast<unsigned>(state.chapter)), detailed};
	if (campaign.id == "tideglass") {
		tide(scene);
		stage(scene, state, Biome::Tide, tide_surface, tide_actors);
	} else if (campaign.id == "brass-orchard") {
		brass(scene);
		stage(scene, state, Biome::Brass, brass_surface, brass_actors);
	} else if (campaign.id == "afterlight") {
		afterlight(scene);
		stage(scene, state, Biome::Afterlight, star_surface, star_actors);
	} else {
		night(scene);
		stage(scene, state, Biome::Night, night_surface, night_actors);
	}
	if (crest) {
		draw_crest(scene, *crest);
	}
}

}
