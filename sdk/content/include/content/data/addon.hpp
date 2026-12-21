#pragma once

#include <foundation/base/scalars.hpp>

#include <string>
#include <string_view>

namespace content::data {

using namespace foundation::scalars;

enum class Feature : u8 { Forecast, Lighting };

struct Addon {
    std::string id;
    Feature feature;
};

Addon parse_addon(std::string_view json);

} // namespace content::data
