#pragma once

#include <bof3/combat_formulas.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/menu_labels.hpp>
#include <bof3/title_sequence.hpp>
#include <bof3/types.hpp>
#include <foundation/io/vfs.hpp>

#include "input.hpp"
#include "texture_pack.hpp"

#include <expected>
#include <optional>
#include <span>
#include <string>

namespace bof3 {

struct CampaignData {
    MenuLabels labels;
    TitleSequence::Timing title;
    InputRepeat::Cadence repeat;
    InventoryRules::Rewards rewards;
    TexturePack textures;
    Progression progression{};
    u32 encounter_percent{100};
    std::optional<EscapeBonuses> escape_bonuses;
    foundation::io::vfs media;

    [[nodiscard]] static std::expected<CampaignData, std::string> load(std::span<const std::string> paths);
};

} // namespace bof3
