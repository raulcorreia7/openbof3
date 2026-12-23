#pragma once

#include <bof3/combat_formulas.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/menu_labels.hpp>
#include <bof3/title_sequence.hpp>
#include <bof3/types.hpp>
#include <engine/base/io/vfs.hpp>
#include <engine/sim/mod_profile.hpp>

#include "campaign_catalog.hpp"
#include "dialogue/dialogue_pack.hpp"
#include "input.hpp"
#include "texture_pack.hpp"

#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace sim {
class SimWorld;
}

namespace openbof::modding {
class ModRuntime;
}

namespace bof3 {

struct CampaignData {
    static constexpr u32 kDefaultEncounterPercent = 100u;

    MenuLabels labels;
    TitleSequence::Timing title;
    InputRepeat::Cadence repeat;
    InventoryRules::Rewards rewards;
    TexturePack textures;
    CampaignCatalog catalog;
    Progression progression{};
    u32 encounter_percent{kDefaultEncounterPercent};
    std::optional<EscapeBonuses> escape_bonuses;
    io::Vfs media;
    // Optional opt-in story preview: a selected pack with dialogue.toml and its
    // localized text layers, validated during prepare and installed by the game.
    std::optional<DialoguePack> dialogue;
    std::unique_ptr<openbof::modding::ModRuntime> control;

    CampaignData();
    CampaignData(CampaignData&&) noexcept;
    CampaignData& operator=(CampaignData&&) noexcept;
    CampaignData(const CampaignData&) = delete;
    CampaignData& operator=(const CampaignData&) = delete;
    ~CampaignData();

    [[nodiscard]] static std::expected<CampaignData, std::string>
    Prepare(std::span<const std::string> paths, sim::SimWorld& world, sim::ModStateSnapshot state = {});
};

} // namespace bof3
