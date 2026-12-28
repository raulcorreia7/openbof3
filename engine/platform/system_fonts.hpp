#pragma once

#include <engine/core/strings.hpp>

#include <vector>

namespace platform {

struct SystemFontPaths {
    std::vector<core::Str> primary;
    std::vector<core::Str> fallbacks;
};

[[nodiscard]] SystemFontPaths DefaultSystemFontPaths();

} // namespace platform
