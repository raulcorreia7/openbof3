#pragma once

#include <engine/base/scalars.hpp>

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace openbof::content {

using namespace core;
struct Chapter {
    std::string place, intro, foe, choice_a, choice_b, outro;
    i32 hp, power, price;
};

struct Campaign {
    std::string id, title, tagline, hero, ability, item, ending_a, ending_b;
    std::array<u32, 4> palette;
    i32 max_hp, attack, heal;
    std::vector<Chapter> chapters;
};

Campaign parse_campaign(std::string_view json);
} // namespace openbof::content
