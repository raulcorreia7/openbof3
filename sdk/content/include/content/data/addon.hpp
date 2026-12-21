#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace content::data {

enum class Feature : std::uint8_t { Forecast, Lighting };

struct Addon {
    std::string id;
    Feature feature;
};

Addon parse_addon(std::string_view json);

} // namespace content::data
