#include "campaign_data.hpp"

#include <bof3/types.hpp>
#include <openbof/modding/mod_runtime.hpp>

#include "campaign_mount_internal.hpp"

#include <exception>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

using namespace openbof;
using namespace openbof::modding;
using namespace campaign_detail;

const std::string& Writer(const Prototype& row) {
    return row.override_history.empty() ? row.source_mod : row.override_history.back();
}

void RegisterCampaignSchemas(PrototypeRegistry& prototypes) {
    RegisterCampaignCatalogSchemas(prototypes);
    constexpr f64 kLimit = std::numeric_limits<u32>::max();
    prototypes.RegisterSchema({"menu_label", {{"text", PrototypeFieldType::String, true, {}, {}, true, {}}}, false});
    prototypes.RegisterSchema({"timing",
                               {
                                   {"title_banner", PrototypeFieldType::Int, false, 1, kLimit, false, {}},
                                   {"title_prompt", PrototypeFieldType::Int, false, 1, kLimit, false, {}},
                                   {"repeat_delay", PrototypeFieldType::Int, false, 1, kLimit, false, {}},
                                   {"repeat_interval", PrototypeFieldType::Int, false, 1, kLimit, false, {}},
                                   {"reward_duration", PrototypeFieldType::Int, false, 0, kLimit, false, {}},
                               },
                               false});
    constexpr f64 kEscapeLimit = EscapeBonuses::kLimit;
    prototypes.RegisterSchema({"combat_formula",
                               {
                                   {"first_attempt", PrototypeFieldType::Int, true, 0, kEscapeLimit, false, {}},
                                   {"second_attempt", PrototypeFieldType::Int, true, 0, kEscapeLimit, false, {}},
                                   {"first_attempt_low_hp", PrototypeFieldType::Int, true, 0, kEscapeLimit, false, {}},
                                   {"second_attempt_low_hp", PrototypeFieldType::Int, true, 0, kEscapeLimit, false, {}},
                               },
                               false});
    constexpr f64 kMaxEncounterPercent = 400.0;
    prototypes.RegisterSchema(
        {"encounter", {{"percent", PrototypeFieldType::Int, false, 0, kMaxEncounterPercent, false, {}}}, false});
    prototypes.RegisterSchema({"progression",
                               {
                                   {"hp", PrototypeFieldType::Int, false, 0, Progression::kFullCap, false, {}},
                                   {"ap", PrototypeFieldType::Int, false, 0, Progression::kFullCap, false, {}},
                                   {"stat", PrototypeFieldType::Int, false, 0, Progression::kFullCap, false, {}},
                               },
                               false});
}

Check ReadLabel(CampaignData& settings, const Prototype& row) {
    const auto text = row.GetString("text");
    if (!MenuLabels::Known(row.id)) return std::unexpected(Writer(row) + ": unknown menu label '" + row.id + "'");
    if (!text || !MenuLabels::FitsClassic(row.id, *text) || !settings.labels.Replace(row.id, *text))
        return std::unexpected(Writer(row) + ": label '" + row.id +
                               "' must fit its window (4 characters for commands, 10 for headings)"
                               " and use ASCII letters, digits and spaces with at least one letter or digit");
    return {};
}

Check ReadEscape(CampaignData& settings, const Prototype& row) {
    if (row.id != "escape") return std::unexpected(Writer(row) + ": expected combat_formula/escape");
    // All four bonuses are required and range-checked by the schema.
    settings.escape_bonuses = EscapeBonuses{static_cast<u32>(row.GetInt("first_attempt").value()),
                                            static_cast<u32>(row.GetInt("second_attempt").value()),
                                            static_cast<u32>(row.GetInt("first_attempt_low_hp").value()),
                                            static_cast<u32>(row.GetInt("second_attempt_low_hp").value())};
    return {};
}

Check ReadTiming(CampaignData& settings, const Prototype& row) {
    if (row.id != "campaign" || row.fields.empty())
        return std::unexpected(Writer(row) + ": expected timing/campaign with at least one setting");
    if (auto ticks = row.GetInt("title_banner")) settings.title.banner = static_cast<u32>(*ticks);
    if (auto ticks = row.GetInt("title_prompt")) settings.title.prompt = static_cast<u32>(*ticks);
    if (auto delay = row.GetInt("repeat_delay")) settings.repeat.delay = static_cast<u32>(*delay);
    if (auto interval = row.GetInt("repeat_interval")) settings.repeat.interval = static_cast<u32>(*interval);
    if (auto duration = row.GetInt("reward_duration")) settings.rewards.duration = static_cast<u64>(*duration);
    return {};
}

Check ReadSetting(CampaignData& settings, const Prototype& row) {
    if (row.category == "menu_label") return ReadLabel(settings, row);
    if (row.category == "timing") return ReadTiming(settings, row);
    if (row.category == "combat_formula") return ReadEscape(settings, row);
    if (row.category == "encounter") {
        const auto percent = row.GetInt("percent");
        if (row.id != "pacing" || !percent)
            return std::unexpected(Writer(row) + ": expected encounter/pacing with percent from 0 to 400");
        settings.encounter_percent = static_cast<u32>(*percent);
        return {};
    }
    if (row.category == "progression") {
        if (row.id != "limits" || row.fields.empty())
            return std::unexpected(Writer(row) + ": expected progression/limits with at least one setting");
        if (auto hp = row.GetInt("hp")) settings.progression.hp_limit = static_cast<u32>(*hp);
        if (auto ap = row.GetInt("ap")) settings.progression.ap_limit = static_cast<u32>(*ap);
        if (auto stat = row.GetInt("stat")) settings.progression.stat_limit = static_cast<u32>(*stat);
        return {};
    }
    return std::unexpected(Writer(row) + ": unsupported campaign category '" + row.category + "'");
}

struct CollectedLayers {
    std::vector<TexturePack::Layer> textures;
    std::vector<DialoguePackLayer> dialogue;
    std::string dialogue_pack;
};

std::expected<CollectedLayers, std::string> CollectPackLayers(CampaignData& settings, const TwoStageModLoader& loader,
                                                              const CampaignPacks& packs) {
    CollectedLayers out;
    out.textures.reserve(packs.layers.size());
    out.dialogue.reserve(packs.layers.size());
    for (const auto& pack : loader.Plan().order) {
        const auto layer = packs.layers.find(pack.id);
        if (layer == packs.layers.end()) continue;
        out.textures.push_back({layer->second.source.get(), layer->second.enhanced, pack.id});
        out.dialogue.push_back({pack.id, layer->second.source.get()});
        if (layer->second.emi) settings.media.Add(layer->second.source);
        if (layer->second.dialogue) {
            if (!out.dialogue_pack.empty())
                return std::unexpected("multiple dialogue story packs selected: " + out.dialogue_pack + " and " +
                                       pack.id);
            out.dialogue_pack = pack.id;
        }
    }
    return out;
}

Check ApplyStagedPrototypes(CampaignData& settings, const PrototypeRegistry& prototypes) {
    for (const auto& category : prototypes.Categories()) {
        if (category == "master" || category == "dragon_gene" || category == "party_member") continue;
        for (const auto& id : prototypes.Ids(category)) {
            if (auto result = ReadSetting(settings, *prototypes.find(category, id)); !result) return result;
        }
    }
    return {};
}

Check StageCampaign(CampaignData& settings, TwoStageModLoader& loader, CampaignPacks& packs) {
    RegisterCampaignSchemas(loader.Prototypes());
    if (auto plan = loader.PlanMods(std::move(packs.packages), {1, 0, 0}, io::PackageOrder::ByRequest); !plan)
        return std::unexpected(Describe(plan.error()));
    if (auto data = loader.RunStage1Data(); !data) return std::unexpected(Describe(data.error()));
    auto catalog = ImportCampaignCatalog(loader.Prototypes());
    if (!catalog) return std::unexpected(Describe(catalog.error()));
    settings.catalog = std::move(*catalog);
    auto layers = CollectPackLayers(settings, loader, packs);
    if (!layers) return std::unexpected(std::move(layers.error()));
    auto textures = TexturePack::Load(layers->textures);
    if (!textures) return std::unexpected(textures.error());
    settings.textures = std::move(*textures);
    if (auto applied = ApplyStagedPrototypes(settings, loader.Prototypes()); !applied) return applied;
    if (!packs.has_control && settings.textures.empty() && packs.profile_id.empty() &&
        loader.Prototypes().TotalCount() == 0 && settings.media.empty() && layers->dialogue_pack.empty())
        return std::unexpected("Expected menu_label, timing, combat_formula, progression or encounter data");
    if (!layers->dialogue_pack.empty()) {
        auto loaded = LoadDialoguePack(layers->dialogue, {.pack_id = std::move(layers->dialogue_pack), .locale = "en"});
        if (!loaded) return std::unexpected(std::move(loaded.error()));
        settings.dialogue = std::move(*loaded);
    }
    return {};
}

} // namespace

std::expected<CampaignData, std::string> CampaignData::Prepare(std::span<const std::string> paths, sim::SimWorld& world,
                                                               sim::ModStateSnapshot state) try {
    if (world.Dispatching()) return std::unexpected("Cannot load campaign packs during dispatch");
    CampaignData settings;
    if (paths.empty()) return settings;
    auto packs = MountPacks(paths);
    if (!packs) return std::unexpected(std::move(packs.error()));
    std::optional<TwoStageModLoader> data_only;
    if (packs->has_control)
        settings.control = std::make_unique<ModRuntime>(world, std::move(state));
    else
        data_only.emplace(world);
    auto& loader = settings.control ? settings.control->Loader() : *data_only;
    if (auto staged = StageCampaign(settings, loader, *packs); !staged)
        return std::unexpected(std::move(staged.error()));
    settings.textures.m_high_resolution = !packs->profile_id.empty();
    return settings;
} catch (const std::exception& error) {
    return std::unexpected(error.what());
}

CampaignData::CampaignData() = default;
CampaignData::CampaignData(CampaignData&&) noexcept = default;
CampaignData& CampaignData::operator=(CampaignData&&) noexcept = default;
CampaignData::~CampaignData() = default;

} // namespace bof3
