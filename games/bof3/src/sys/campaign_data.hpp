#pragma once

#include <bof3/combat_formulas.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/menu_labels.hpp>
#include <bof3/title_sequence.hpp>
#include <bof3/types.hpp>
#include <engine/sim/mod_profile.hpp>
#include <foundation/io/vfs.hpp>

#include "campaign_catalog.hpp"
#include "dialogue/dialogue_pack.hpp"
#include "input.hpp"
#include "texture_pack.hpp"

#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace engine::sim {
class SimWorld;
}

namespace openbof3::sdk::modding {
class ModRuntime;
}

namespace bof3 {

struct CampaignData {
    MenuLabels labels;
    TitleSequence::Timing title;
    InputRepeat::Cadence repeat;
    InventoryRules::Rewards rewards;
    TexturePack textures;
    CampaignCatalog catalog;
    Progression progression{};
    u32 encounter_percent{100};
    std::optional<EscapeBonuses> escape_bonuses;
    foundation::io::vfs media;
    // Optional opt-in story preview: a selected pack with dialogue.toml and its
    // localized text layers, validated during prepare and installed by the game.
    std::optional<DialoguePack> dialogue;
    std::unique_ptr<openbof3::sdk::modding::ModRuntime> control;

    CampaignData();
    CampaignData(CampaignData&&) noexcept;
    CampaignData& operator=(CampaignData&&) noexcept;
    CampaignData(const CampaignData&) = delete;
    CampaignData& operator=(const CampaignData&) = delete;
    ~CampaignData();

    [[nodiscard]] static std::expected<CampaignData, std::string>
    prepare(std::span<const std::string> paths, engine::sim::SimWorld& world, engine::sim::ModStateSnapshot state = {});
};

} // namespace bof3
