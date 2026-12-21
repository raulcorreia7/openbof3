#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace content::data {

using namespace foundation::scalars;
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
} // namespace content::data
