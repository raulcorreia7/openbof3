#pragma once

#include <engine/base/scalars.hpp>

#include <string>
#include <string_view>

namespace openbof::content {

using namespace core;

enum class Feature : u8 { Forecast, Lighting };

struct Addon {
    std::string id;
    Feature feature;
};

Addon ParseAddon(std::string_view json);

} // namespace openbof::content
