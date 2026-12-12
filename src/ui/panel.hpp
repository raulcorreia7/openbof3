#pragma once

#include "presentation/meadow.hpp"
#include <string_view>

namespace reborn::ui {
// Logical coordinates relative to the safe area. Draws are pinned to the screen.
struct Panel {
	presentation::Scene& scene;
	presentation::Viewport view;
	int width() const { return view.safe.width / view.scale; }
	int height() const { return view.safe.height / view.scale; }
	void box(int x, int y, int width, int height, engine::render::Color color);
	void text(int x, int y, std::string_view label, engine::render::Color color);
};

inline constexpr engine::render::Color paper{252, 240, 216}, gold{255, 195, 107}, ink{24, 31, 56};
}
