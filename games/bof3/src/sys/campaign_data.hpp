#pragma once

#include <bof3/inventory_rules.hpp>
#include <bof3/menu_labels.hpp>
#include <bof3/title_sequence.hpp>

#include "input.hpp"

#include <expected>
#include <span>
#include <string>

namespace bof3 {

struct CampaignData {
    MenuLabels labels;
    TitleSequence::Timing title;
    InputRepeat::Cadence repeat;
    InventoryRules::Rewards rewards;

    [[nodiscard]] static std::expected<CampaignData, std::string> load(std::span<const std::string> paths);
};

} // namespace bof3
