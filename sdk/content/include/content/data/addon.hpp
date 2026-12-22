#pragma once

#include <engine/base/scalars.hpp>

#include <string>
#include <string_view>

namespace bof3::data {

using namespace core;

enum class Feature : u8 { Forecast, Lighting };

struct Addon {
    std::string id;
    Feature feature;
};

Addon parse_addon(std::string_view json);

} // namespace bof3::data
