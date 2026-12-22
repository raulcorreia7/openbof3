#pragma once

#include <openbof/sdk/game_api.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "sys/campaign_data.hpp"
#include "sys/campaign_mods.hpp"

#include <expected>
#include <span>
#include <string>

namespace bof3 {

struct PackState {
    bool loaded{};
    CampaignMods mods;
};

[[nodiscard]] std::span<const core::Str> selected_packs(const EngineApi* api, const sim::HostBridge& bridge);

[[nodiscard]] std::expected<CampaignData, std::string> prepare_campaign(const EngineApi* api,
                                                                        const sim::HostBridge& host);

[[nodiscard]] std::expected<void, std::string> apply_campaign_data(const EngineApi* api, CampaignData&& data);

void reload_packs(const EngineApi* api, sim::HostBridge& host);

} // namespace bof3
