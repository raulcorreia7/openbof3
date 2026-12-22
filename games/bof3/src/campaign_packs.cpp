#include "campaign_packs.hpp"

#include <bof3/field_controls.hpp>
#include <bof3/session.hpp>
#include <engine/sim/mod_profile.hpp>
#include <openbof/modding/mod_runtime.hpp>

#include "sys/campaign_catalog.hpp"
#include "sys/dialogue/dialogue_preview.hpp"
#include "sys/input.hpp"

#include <entt/entity/registry.hpp>
#include <optional>
#include <utility>

namespace bof3 {
namespace {

using namespace sim;
using namespace core;

entt::registry::context& RegistryContext(const EngineApi* api) {
    return static_cast<entt::registry*>(api->registry)->ctx();
}

std::expected<void, std::string> ValidateCampaign(const Session& session, const CampaignData& data) {
    if (!session.disc || !session.load_media) {
        if (!data.media.empty()) return std::unexpected("Session does not support media replacements");
        return {};
    }
    // Removing active media also requires a session check.
    std::string error;
    if (!session.load_media(*session.disc, data.media, error)) return std::unexpected(std::move(error));
    return {};
}

} // namespace

// Older hosts pass a single path in the bridge. A world selection takes precedence.
std::span<const Str> SelectedPacks(const EngineApi* api, const HostBridge& bridge) {
    if (bridge.perf.vanilla_mode) return {};
    if (const auto* selection = RegistryContext(api).find<ModSources>()) return selection->paths;
    if (bridge.mod_path.empty()) return {};
    return {&bridge.mod_path, 1};
}

std::expected<CampaignData, std::string> PrepareCampaign(const EngineApi* api, const HostBridge& host) {
    auto& ctx = RegistryContext(api);
    auto& world = *static_cast<SimWorld*>(api->world);
    const auto* snapshot = ctx.find<ModStateSnapshot>();
    if (auto* pack = ctx.find<PackState>()) {
        return CampaignData::Prepare(SelectedPacks(api, host), world, pack->mods.CandidateState(snapshot));
    }
    return CampaignData::Prepare(SelectedPacks(api, host), world, snapshot ? *snapshot : ModStateSnapshot{});
}

std::expected<void, std::string> ApplyCampaignData(const EngineApi* api, CampaignData&& data) {
    auto& ctx = RegistryContext(api);
    auto& pack = ctx.get<PackState>();
    auto& combat = ctx.get<CombatFormulas>();
    auto& encounters = ctx.get<FieldControls>().encounters;
    auto* preview = ctx.find<DialoguePreview>();
    if (preview && data.dialogue && !preview->Accepts(*data.dialogue))
        return std::unexpected("Dialogue: cannot replace the active story with pack '" + data.dialogue->pack_id + "'");

    std::optional<ModStateSnapshot> preserved;
    if (const auto* host_state = ctx.find<ModStateSnapshot>(); host_state && pack.mods.Active() && !data.control)
        preserved = pack.mods.CandidateState(host_state);

    const auto& session = *static_cast<const Session*>(ctx.get<HostBridge>().content.data.get());
    auto validate = [&] { return ValidateCampaign(session, data); };
    if (auto applied = pack.mods.Commit(std::move(data.control), combat, encounters, ctx, validate); !applied)
        return applied;

    pack.loaded = !SelectedPacks(api, ctx.get<HostBridge>()).empty();
    if (preview) {
        auto applied = data.dialogue ? preview->ChoosePack(std::move(*data.dialogue)) : preview->clear();
        if (!applied) return std::unexpected("Dialogue: " + applied.error());
    }
    ctx.get<CampaignCatalog>() = std::move(data.catalog);
    ctx.get<TexturePack>() = std::move(data.textures);
    ctx.get<MenuLabels>() = std::move(data.labels);
    ctx.get<TitleSequence>().timing = data.title;
    ctx.get<InputRepeat>().cadence = data.repeat;
    ctx.get<InventoryRules>().rewards = data.rewards;
    encounters.percent = data.encounter_percent;
    combat.escape_bonuses = data.escape_bonuses;
    combat.progression = data.progression;
    if (auto* host_state = ctx.find<ModStateSnapshot>()) {
        if (pack.mods.Active()) {
            pack.mods.PublishSnapshot(*host_state);
        } else if (preserved) {
            *host_state = std::move(*preserved);
        }
    }
    return {};
}

void ReloadPacks(const EngineApi* api, HostBridge& host) {
    const auto* selection = RegistryContext(api).find<ModSources>();
    if (host.perf.vanilla_mode ||
        (!selection && host.mod_path.empty() && !RegistryContext(api).get<PackState>().loaded))
        return;
    auto data = PrepareCampaign(api, host);
    if (!data) {
        host.frame.status_banner = "Campaign mod: " + data.error();
        return;
    }
    if (auto result = ApplyCampaignData(api, std::move(*data)); !result) {
        host.frame.status_banner = "Campaign mod: " + result.error();
        return;
    }
    host.frame.status_banner.clear();
    ++host.frame.reload_count;
}

} // namespace bof3
