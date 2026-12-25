#pragma once

#include <engine/core/scalars.hpp>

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

inline constexpr usize kCampaignPaletteSize = 4;

struct Campaign {
    std::string id, title, tagline, hero, ability, item, ending_a, ending_b;
    std::array<u32, kCampaignPaletteSize> palette;
    i32 max_hp, attack, heal;
    std::vector<Chapter> chapters;
};

Campaign ParseCampaign(std::string_view json);
} // namespace openbof::content
