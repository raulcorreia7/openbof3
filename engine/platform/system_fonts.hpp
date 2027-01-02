#pragma once

#include <engine/core/strings.hpp>

#include <memory>
#include <vector>

namespace platform {

struct SystemFontPaths {
    std::vector<core::Str> primary;
    std::vector<core::Str> fallbacks;
};

[[nodiscard]] SystemFontPaths DefaultSystemFontPaths();
[[nodiscard]] std::shared_ptr<const std::vector<core::byte>> ReadFontBytes(core::StrView name);

} // namespace platform
