#pragma once

#include <bof3/inventory_rules.hpp>
#include <bof3/title_sequence.hpp>

#include "input.hpp"

#include <expected>
#include <string>

namespace bof3 {

struct CampaignTiming {
    TitleSequence::Timing title;
    InputRepeat::Cadence repeat;
    InventoryRules::Rewards rewards;

    [[nodiscard]] static std::expected<CampaignTiming, std::string> load(const std::string& path);
};

} // namespace bof3
