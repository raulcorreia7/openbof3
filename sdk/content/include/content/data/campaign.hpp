#pragma once

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace content::data {
struct Chapter {
    std::string place, intro, foe, choice_a, choice_b, outro;
    int hp, power, price;
};

struct Campaign {
    std::string id, title, tagline, hero, ability, item, ending_a, ending_b;
    std::array<unsigned, 4> palette;
    int max_hp, attack, heal;
    std::vector<Chapter> chapters;
};

Campaign parse_campaign(std::string_view json);
} // namespace content::data
