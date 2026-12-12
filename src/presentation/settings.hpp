#pragma once

#include <engine/render.hpp>
#include <chrono>

namespace reborn::presentation {
// The scale changes internal pixels per logical pixel, never the number of cells visible.
struct Settings {
	int scale = 2;
	bool widescreen = true;
	bool reduced_motion = false;
	bool operator==(const Settings&) const = default;
};

struct Viewport {
	int width, height, scale;
	engine::render::Rect safe;
};

// Aspect is taken from the drawable. Narrow screens use a 4:3 letterbox policy.
// The safe area stays centered at up to 16:9 with a logical 12-pixel inset.
Viewport viewport(Settings, int drawable_width, int drawable_height);

inline constexpr auto step_time = std::chrono::milliseconds(100);
}
