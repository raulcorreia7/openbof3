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

const std::string& writer(const Prototype& row) {
    return row.override_history.empty() ? row.source_mod : row.override_history.back();
}

void register_campaign_schemas(PrototypeRegistry& prototypes) {
    register_campaign_catalog_schemas(prototypes);
    constexpr f64 limit = std::numeric_limits<u32>::max();
    prototypes.register_schema({"menu_label", {{"text", PrototypeFieldType::String, true, {}, {}, true, {}}}, false});
    prototypes.register_schema({"timing",
                                {
                                    {"title_banner", PrototypeFieldType::Int, false, 1, limit, false, {}},
                                    {"title_prompt", PrototypeFieldType::Int, false, 1, limit, false, {}},
                                    {"repeat_delay", PrototypeFieldType::Int, false, 1, limit, false, {}},
                                    {"repeat_interval", PrototypeFieldType::Int, false, 1, limit, false, {}},
                                    {"reward_duration", PrototypeFieldType::Int, false, 0, limit, false, {}},
                                },
                                false});
    constexpr f64 escape_limit = EscapeBonuses::limit;
    prototypes.register_schema(
        {"combat_formula",
         {
             {"first_attempt", PrototypeFieldType::Int, true, 0, escape_limit, false, {}},
             {"second_attempt", PrototypeFieldType::Int, true, 0, escape_limit, false, {}},
             {"first_attempt_low_hp", PrototypeFieldType::Int, true, 0, escape_limit, false, {}},
             {"second_attempt_low_hp", PrototypeFieldType::Int, true, 0, escape_limit, false, {}},
         },
         false});
    prototypes.register_schema({"encounter", {{"percent", PrototypeFieldType::Int, false, 0, 400, false, {}}}, false});
    prototypes.register_schema({"progression",
                                {
                                    {"hp", PrototypeFieldType::Int, false, 0, Progression::full_cap, false, {}},
                                    {"ap", PrototypeFieldType::Int, false, 0, Progression::full_cap, false, {}},
                                    {"stat", PrototypeFieldType::Int, false, 0, Progression::full_cap, false, {}},
                                },
                                false});
}

Check read_label(CampaignData& settings, const Prototype& row) {
    const auto text = row.get_string("text");
    if (!MenuLabels::known(row.id)) return std::unexpected(writer(row) + ": unknown menu label '" + row.id + "'");
    if (!text || !MenuLabels::fits_classic(row.id, *text) || !settings.labels.replace(row.id, *text))
        return std::unexpected(writer(row) + ": label '" + row.id +
                               "' must fit its window (4 characters for commands, 10 for headings)"
                               " and use ASCII letters, digits and spaces with at least one letter or digit");
    return {};
}

Check read_escape(CampaignData& settings, const Prototype& row) {
    if (row.id != "escape") return std::unexpected(writer(row) + ": expected combat_formula/escape");
    // All four bonuses are required and range-checked by the schema.
    settings.escape_bonuses = EscapeBonuses{static_cast<u32>(row.get_int("first_attempt").value()),
                                            static_cast<u32>(row.get_int("second_attempt").value()),
                                            static_cast<u32>(row.get_int("first_attempt_low_hp").value()),
                                            static_cast<u32>(row.get_int("second_attempt_low_hp").value())};
    return {};
}

Check read_timing(CampaignData& settings, const Prototype& row) {
    if (row.id != "campaign" || row.fields.empty())
        return std::unexpected(writer(row) + ": expected timing/campaign with at least one setting");
    if (auto ticks = row.get_int("title_banner")) settings.title.banner = static_cast<u32>(*ticks);
    if (auto ticks = row.get_int("title_prompt")) settings.title.prompt = static_cast<u32>(*ticks);
    if (auto delay = row.get_int("repeat_delay")) settings.repeat.delay = static_cast<u32>(*delay);
    if (auto interval = row.get_int("repeat_interval")) settings.repeat.interval = static_cast<u32>(*interval);
    if (auto duration = row.get_int("reward_duration")) settings.rewards.duration = static_cast<u64>(*duration);
    return {};
}

Check read_setting(CampaignData& settings, const Prototype& row) {
    if (row.category == "menu_label") return read_label(settings, row);
    if (row.category == "timing") return read_timing(settings, row);
    if (row.category == "combat_formula") return read_escape(settings, row);
    if (row.category == "encounter") {
        const auto percent = row.get_int("percent");
        if (row.id != "pacing" || !percent)
            return std::unexpected(writer(row) + ": expected encounter/pacing with percent from 0 to 400");
        settings.encounter_percent = static_cast<u32>(*percent);
        return {};
    }
    if (row.category == "progression") {
        if (row.id != "limits" || row.fields.empty())
            return std::unexpected(writer(row) + ": expected progression/limits with at least one setting");
        if (auto hp = row.get_int("hp")) settings.progression.hp_limit = static_cast<u32>(*hp);
        if (auto ap = row.get_int("ap")) settings.progression.ap_limit = static_cast<u32>(*ap);
        if (auto stat = row.get_int("stat")) settings.progression.stat_limit = static_cast<u32>(*stat);
        return {};
    }
    return std::unexpected(writer(row) + ": unsupported campaign category '" + row.category + "'");
}

struct CollectedLayers {
    std::vector<TexturePack::Layer> textures;
    std::vector<DialoguePackLayer> dialogue;
    std::string dialogue_pack;
};

std::expected<CollectedLayers, std::string> collect_pack_layers(CampaignData& settings, const TwoStageModLoader& loader,
                                                                const CampaignPacks& packs) {
    CollectedLayers out;
    out.textures.reserve(packs.layers.size());
    out.dialogue.reserve(packs.layers.size());
    for (const auto& pack : loader.plan().order) {
        const auto layer = packs.layers.find(pack.id);
        if (layer == packs.layers.end()) continue;
        out.textures.push_back({layer->second.source.get(), layer->second.enhanced, pack.id});
        out.dialogue.push_back({pack.id, layer->second.source.get()});
        if (layer->second.emi) settings.media.add(layer->second.source);
        if (layer->second.dialogue) {
            if (!out.dialogue_pack.empty())
                return std::unexpected("multiple dialogue story packs selected: " + out.dialogue_pack + " and " +
                                       pack.id);
            out.dialogue_pack = pack.id;
        }
    }
    return out;
}

Check apply_staged_prototypes(CampaignData& settings, const PrototypeRegistry& prototypes) {
    for (const auto& category : prototypes.categories()) {
        if (category == "master" || category == "dragon_gene" || category == "party_member") continue;
        for (const auto& id : prototypes.ids(category)) {
            if (auto result = read_setting(settings, *prototypes.find(category, id)); !result) return result;
        }
    }
    return {};
}

Check stage_campaign(CampaignData& settings, TwoStageModLoader& loader, CampaignPacks& packs) {
    register_campaign_schemas(loader.prototypes());
    if (auto plan = loader.plan_mods(std::move(packs.packages), {1, 0, 0}, io::package_order::by_request); !plan)
        return std::unexpected(describe(plan.error()));
    if (auto data = loader.run_stage1_data(); !data) return std::unexpected(describe(data.error()));
    auto catalog = import_campaign_catalog(loader.prototypes());
    if (!catalog) return std::unexpected(describe(catalog.error()));
    settings.catalog = std::move(*catalog);
    auto layers = collect_pack_layers(settings, loader, packs);
    if (!layers) return std::unexpected(std::move(layers.error()));
    auto textures = TexturePack::load(layers->textures);
    if (!textures) return std::unexpected(textures.error());
    settings.textures = std::move(*textures);
    if (auto applied = apply_staged_prototypes(settings, loader.prototypes()); !applied) return applied;
    if (!packs.has_control && settings.textures.empty() && packs.profile_id.empty() &&
        loader.prototypes().total_count() == 0 && settings.media.empty() && layers->dialogue_pack.empty())
        return std::unexpected("Expected menu_label, timing, combat_formula, progression or encounter data");
    if (!layers->dialogue_pack.empty()) {
        auto loaded =
            load_dialogue_pack(layers->dialogue, {.pack_id = std::move(layers->dialogue_pack), .locale = "en"});
        if (!loaded) return std::unexpected(std::move(loaded.error()));
        settings.dialogue = std::move(*loaded);
    }
    return {};
}

} // namespace

std::expected<CampaignData, std::string> CampaignData::prepare(std::span<const std::string> paths, sim::SimWorld& world,
                                                               sim::ModStateSnapshot state) try {
    if (world.dispatching()) return std::unexpected("Cannot load campaign packs during dispatch");
    CampaignData settings;
    if (paths.empty()) return settings;
    auto packs = mount_packs(paths);
    if (!packs) return std::unexpected(std::move(packs.error()));
    std::optional<TwoStageModLoader> data_only;
    if (packs->has_control)
        settings.control = std::make_unique<ModRuntime>(world, std::move(state));
    else
        data_only.emplace(world);
    auto& loader = settings.control ? settings.control->loader() : *data_only;
    if (auto staged = stage_campaign(settings, loader, *packs); !staged)
        return std::unexpected(std::move(staged.error()));
    settings.textures.high_resolution_ = !packs->profile_id.empty();
    return settings;
} catch (const std::exception& error) {
    return std::unexpected(error.what());
}

CampaignData::CampaignData() = default;
CampaignData::CampaignData(CampaignData&&) noexcept = default;
CampaignData& CampaignData::operator=(CampaignData&&) noexcept = default;
CampaignData::~CampaignData() = default;

} // namespace bof3
