#pragma once

#include <bof3/inventory_rules.hpp>

#include "input.hpp"

#include <expected>
#include <string>

namespace bof3 {

struct CampaignTiming {
    InputRepeat::Cadence repeat;
    InventoryRules::Rewards rewards;

    [[nodiscard]] static std::expected<CampaignTiming, std::string> load(const std::string& path);
};

} // namespace bof3
