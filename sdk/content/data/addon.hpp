#pragma once

#include <engine/core/scalars.hpp>

#include <string>
#include <string_view>

namespace sdk::content {

using core::u8;

enum class Feature : u8 { Forecast, Lighting };

struct Addon {
    std::string id;
    Feature feature;
};

Addon ParseAddon(std::string_view json);

} // namespace sdk::content
