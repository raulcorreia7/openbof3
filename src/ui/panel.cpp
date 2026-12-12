#include "ui/panel.hpp"

#include <engine/render_text.hpp>
#include <array>
#include <algorithm>
#include <string>

namespace reborn::ui {
namespace {
using namespace engine::render;

// Five rows of three bits each. One atlas covers the prototype command labels.
constexpr std::uint16_t digits[]{
	075557, 026227, 071747, 071717, 055711, 074717, 074757, 071222, 075757, 075717,
};
constexpr std::uint16_t letters[]{
	025755, 065656, 034443, 065556, 074647, 074644, 034553, 055755, 072227,
	011152, 055655, 044447, 057755, 057775, 025552, 075744, 025573, 065655,
	034217, 072222, 055557, 055552, 055775, 055255, 055222, 071247,
};
struct Font {
	std::array<Color, 37 * 3 * 5> pixels{};
	std::array<Glyph, 37> glyphs{};

	Font() {
		glyphs[0] = {U' ', {}, 4};
		for (int i = 1; i < 37; ++i) {
			const auto code = i <= 10 ? U'0' + i - 1 : U'A' + i - 11;
			const auto bits = i <= 10 ? digits[i - 1] : letters[i - 11];
			glyphs[i] = {char32_t(code), {i * 3, 0, 3, 5}, 4};
			for (int j = 0; j < 15; ++j) {
				const bool filled = bits & (1 << (14 - j));
				pixels[j / 3 * 111 + i * 3 + j % 3] = {255,255,255,std::uint8_t(filled ? 255 : 0)};
			}
		}
	}
};
}

void Panel::box(int x, int y, int w, int h, Color color) {
	static constexpr Color white[]{{255,255,255}};
	const auto right = std::int16_t(w * view.scale);
	const auto bottom = std::int16_t(h * view.scale);
	const Quad rect{{1, 1, white}, {{{0,0,0,0,color}, {right,0,1,0,color},
	                                {right,bottom,1,1,color}, {0,bottom,0,1,color}}}};
	scene.draws.push_back({10, 0, scene.camera.x + view.safe.x + x * view.scale,
	                      scene.camera.y + view.safe.y + y * view.scale, rect});
}

void Panel::text(int x, int y, std::string_view label, Color color) {
	static const Font font;
	const GlyphAtlas atlas{{111, 5, font.pixels}, font.glyphs, 7};
	const auto count = std::max(0, width() - x) / 8;
	label = label.substr(0, count);
	std::u32string line(label.begin(), label.end());
	for (auto draw : layout_text(atlas, line, {.layer = 10, .tint = color})) {
		draw.x = scene.camera.x + view.safe.x + (x + draw.x * 2) * view.scale;
		draw.y = scene.camera.y + view.safe.y + (y + draw.y * 2) * view.scale;
		for (auto& vertex : std::get<Quad>(draw.content).vertices) {
			vertex.x *= 2 * view.scale;
			vertex.y *= 2 * view.scale;
		}
		scene.draws.push_back(draw);
	}
}
}
