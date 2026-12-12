#include "presentation/settings.hpp"

#include <algorithm>
#include <stdexcept>

namespace reborn::presentation {
Viewport viewport(Settings settings, int drawable_width, int drawable_height) {
	if (settings.scale < 1 || settings.scale > 3 || drawable_width <= 0 || drawable_height <= 0)
		throw std::invalid_argument("Invalid scale or drawable size");

	constexpr int height = 288;
	const auto wide = std::int64_t(height) * drawable_width / drawable_height;
	const int width = settings.widescreen ? std::clamp<std::int64_t>(wide, 384, 896) : 384;
	const int safe_width = std::min(width, 512);
	const int scale = settings.scale;
	return {width * scale, height * scale, scale,
	        {((width - safe_width) / 2 + 12) * scale, 12 * scale,
	         (safe_width - 24) * scale, (height - 24) * scale}};
}
}
