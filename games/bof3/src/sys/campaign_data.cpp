#include "campaign_data.hpp"

#include <bof3/types.hpp>
#include <openbof3/modding/mod_loader.hpp>
#include <openbof3/modding/mod_runtime.hpp>

#include "campaign_pack.hpp"

#include <exception>
#include <limits>
#include <map>
#include <span>
#include <string_view>
#include <toml++/toml.hpp>
#include <utility>
#include <vector>

namespace bof3 {
namespace {
using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;

std::string describe(const ModLoadError& error) {
    auto message = error.message;
    if (!error.mod_id.empty() && !message.contains("'" + error.mod_id + "'")) message = error.mod_id + ": " + message;
    if (!error.validation_issues.empty()) {
        const auto& issue = error.validation_issues.front();
        message += " (" + issue.category + "/" + issue.id;
        if (!issue.field.empty()) message += "." + issue.field;
        message += " " + issue.message + ")";
    }
    return message;
}

std::string describe(const CampaignCatalogIssues& issues) {
    if (issues.empty()) return "Campaign catalog validation failed";
    std::string message = "Campaign catalog validation failed: ";
    for (usize i = 0u; i < issues.size(); ++i) {
        if (i != 0u) message += "; ";
        const auto& issue = issues[i];
        message += issue.category;
        message += "/";
        message += issue.id;
        if (!issue.field.empty()) {
            message += ".";
            message += issue.field;
        }
        message += ": ";
        message += issue.message;
    }
    return message;
}

const std::string& writer(const Prototype& row) {
    return row.override_history.empty() ? row.source_mod : row.override_history.back();
}

std::string validate_display_profile(std::string_view text) {
    toml::table profile;
    try {
        profile = toml::parse(text);
    } catch (const toml::parse_error& error) {
        return "malformed TOML: " + std::string(error.description());
    }
    auto* display = profile["display"].as_table();
    if (profile.size() != 2u || profile["schema_version"].value_exact<i64>() != 2 || !display)
        return "expected schema_version = 2 and display";
    auto* resolution = (*display)["resolution"].as_table();
    auto* rendering = (*display)["rendering"].as_table();
    if (display->size() != 2u || !resolution || !rendering) return "expected display.resolution and display.rendering";
    if (resolution->size() != 1u || (*resolution)["internal_res"].value_exact<i64>() != 4)
        return "expected display.resolution.internal_res = 4";
    const auto geometry = rendering->contains("precise_geometry");
    const auto interpolation = rendering->contains("motion_interpolation");
    const auto scale = (*rendering)["texture_scale"].value_exact<std::string_view>();
    const auto policy = (*rendering)["texture_policy"].value_exact<std::string_view>();
    if (rendering->size() != static_cast<usize>(2u + geometry + interpolation) || !scale || *scale != "4x" || !policy ||
        *policy != "all")
        return R"(expected display.rendering texture_scale = "4x" and texture_policy = "all")";
    if (geometry && !(*rendering)["precise_geometry"].value_exact<bool>()) return "precise_geometry must be a boolean";
    if (interpolation && !(*rendering)["motion_interpolation"].value_exact<std::string_view>())
        return "motion_interpolation must be a string";
    return {};
}

struct MountedCampaign {
    MountedPackage mounted;
    bool profile{};
    bool enhanced{};
};

struct CampaignAssets {
    std::shared_ptr<const foundation::io::mount> source;
    bool enhanced;
    bool emi;
    bool dialogue;
};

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

std::expected<MountedCampaign, std::string> mount_campaign(std::string_view path) {
    auto source = open_package_source(path);
    if (!source) return std::unexpected(describe(source.error()));
    auto mounted = mount_package(source->files);
    if (mounted) return MountedCampaign{std::move(*mounted), false};
    const auto error = std::unexpected(describe(mounted.error()));
    if (source->directory || !source->filename.ends_with(".pk4")) return error;

    // Enhanced v1 archives use their filename as the package ID.
    std::string_view stem = source->filename;
    stem.remove_suffix(4);
    auto& archive = source->files;
    auto root = archive->list("");
    if (!root) return error;
    for (const auto& entry : *root) {
        // Never reinterpret an SDK pack with a broken pack.toml as an Enhanced archive.
        if (entry.name == "pack.toml") return error;
        if (entry.name != "mod.toml" && entry.name != "media" && entry.name != "textures.toml" &&
            entry.name != "profile.toml")
            return error;
    }
    const auto text = foundation::io::read_text(*archive, "mod.toml", 65536);
    if (!text) return error;
    const auto mod = toml::parse(*text);
    const auto id = mod["id"].value_exact<std::string>();
    const auto name = mod["name"].value_exact<std::string_view>();
    const auto description = mod["description"].value_exact<std::string_view>();
    const auto profile = mod["profile"].value_exact<std::string_view>();
    const auto has_description = mod.contains("description");
    const auto has_profile = mod.contains("profile");
    const auto has_textures = mod.contains("textures");
    const auto fields =
        3u + static_cast<u32>(has_description) + static_cast<u32>(has_profile) + static_cast<u32>(has_textures);
    const auto valid_textures = !has_textures || mod["textures"].value_exact<bool>() == true;
    const auto selects_profile = !has_textures && has_profile;
    if (mod.size() != fields || mod["api_version"].value_exact<i64>() != 1 || !id || *id != stem || !name ||
        name->empty() || (!has_textures && !has_profile) || !valid_textures || (has_description && !description) ||
        (has_profile && (!profile || *profile != "profile.toml"))) {
        const auto* const label =
            selects_profile ? "invalid Enhanced v1 profile manifest: " : "invalid Enhanced v1 texture manifest: ";
        return std::unexpected(std::string(label) + error.error());
    }
    if (selects_profile) {
        const auto profile_text = foundation::io::read_text(*archive, "profile.toml", 65536);
        if (!profile_text)
            return std::unexpected("invalid Enhanced v1 display profile: expected profile.toml up to 64 KiB");
        if (auto problem = validate_display_profile(*profile_text); !problem.empty())
            return std::unexpected("invalid Enhanced v1 display profile: " + problem);
    }
    MountedCampaign result;
    result.enhanced = true;
    result.profile = selects_profile;
    result.mounted.package.manifest.id = *id;
    result.mounted.package.manifest.version = {1, 0, 0};
    result.mounted.package.manifest.sdk_api_version = {1, 0, 0};
    result.mounted.assets = std::move(archive);
    return result;
}

using Check = std::expected<void, std::string>;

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

struct CampaignPacks {
    std::vector<ModPackage> packages;
    std::map<std::string, CampaignAssets> layers;
    std::string profile_id;
    bool has_control{};

    Check add(MountedCampaign layer) {
        auto& [mounted, profile, enhanced] = layer;
        auto& package = mounted.package;
        const auto& manifest = package.manifest;
        if (manifest.kind != PackKind::Mod) return std::unexpected(manifest.id + " must be a data mod");
        if (!manifest.replaces.empty()) return std::unexpected(manifest.id + " cannot replace another pack");
        auto render = directory(mounted, "media/render");
        if (!render) return std::unexpected(render.error());
        if (profile && *render)
            return std::unexpected(manifest.id + ": standalone display profile cannot contain media/render");
        auto emi = directory(mounted, "emi");
        if (!emi) return std::unexpected(emi.error());
        const auto story = mounted.assets->stat(dialogue_story_path);
        if (!story && story.error() != foundation::io::vfs_error::not_found)
            return std::unexpected(manifest.id + ": cannot inspect dialogue.toml: " +
                                   std::string(foundation::io::vfs_error_name(story.error())));
        if (story && story->directory) return std::unexpected(manifest.id + ": dialogue.toml must be a file");
        const bool has_dialogue = story.has_value();
        if (package.data_toml_files.empty() && package.data_luau.empty() && package.data_updates_luau.empty() &&
            package.data_final_fixes_luau.empty() && package.control_luau.empty() &&
            package.locale_toml_files.empty() && !*render && !profile && !*emi && !has_dialogue)
            return std::unexpected(manifest.id + " has no campaign data");
        if (profile) {
            if (!profile_id.empty())
                return std::unexpected("duplicate Enhanced v1 display profile: " + profile_id + " and " + manifest.id);
            profile_id = manifest.id;
        }
        has_control |= !package.control_luau.empty();
        layers.emplace(manifest.id, CampaignAssets{std::move(mounted.assets), enhanced, *emi, has_dialogue});
        packages.push_back(std::move(package));
        return {};
    }

    static std::expected<bool, std::string> directory(const MountedPackage& mounted, const std::string& path) {
        const auto entry = mounted.assets->stat(path);
        if (!entry && entry.error() == foundation::io::vfs_error::not_found) return false;
        const auto& id = mounted.package.manifest.id;
        if (!entry)
            return std::unexpected(id + ": cannot read " + path +
                                   " directory: " + std::string(vfs_error_name(entry.error())));
        if (!entry->directory) return std::unexpected(id + ": expected " + path + " directory");
        return true;
    }
};

std::expected<CampaignPacks, std::string> mount_packs(std::span<const std::string> paths) {
    auto base = parse_pack_manifest(campaign_pack);
    if (!base) return std::unexpected(base.error().message);
    CampaignPacks packs;
    packs.packages.reserve(paths.size() + 1);
    packs.packages.emplace_back().manifest = std::move(*base);
    for (const auto& path : paths) {
        if (path.empty()) return std::unexpected("Empty campaign pack path");
        auto layer = mount_campaign(path);
        if (!layer) return std::unexpected(path + ": " + layer.error());
        if (auto added = packs.add(std::move(*layer)); !added) return std::unexpected(added.error());
    }
    return packs;
}

Check stage_campaign(CampaignData& settings, TwoStageModLoader& loader, CampaignPacks& packs) {
    register_campaign_schemas(loader.prototypes());
    if (auto plan = loader.plan_mods(std::move(packs.packages), {1, 0, 0}, foundation::io::package_order::by_request);
        !plan)
        return std::unexpected(describe(plan.error()));
    if (auto data = loader.run_stage1_data(); !data) return std::unexpected(describe(data.error()));
    auto catalog = import_campaign_catalog(loader.prototypes());
    if (!catalog) return std::unexpected(describe(catalog.error()));
    settings.catalog = std::move(*catalog);
    std::vector<TexturePack::Layer> selected;
    selected.reserve(packs.layers.size());
    std::vector<DialoguePackLayer> dialogue_layers;
    dialogue_layers.reserve(packs.layers.size());
    std::string dialogue_pack;
    for (const auto& pack : loader.plan().order) {
        const auto layer = packs.layers.find(pack.id);
        if (layer == packs.layers.end()) continue;
        selected.push_back({layer->second.source.get(), layer->second.enhanced, pack.id});
        dialogue_layers.push_back({pack.id, layer->second.source.get()});
        if (layer->second.emi) settings.media.add(layer->second.source);
        if (layer->second.dialogue) {
            if (!dialogue_pack.empty())
                return std::unexpected("multiple dialogue story packs selected: " + dialogue_pack + " and " + pack.id);
            dialogue_pack = pack.id;
        }
    }
    auto textures = TexturePack::load(selected);
    if (!textures) return std::unexpected(textures.error());
    settings.textures = std::move(*textures);
    const auto& prototypes = loader.prototypes();
    for (const auto& category : prototypes.categories()) {
        if (category == "master" || category == "dragon_gene" || category == "party_member") continue;
        for (const auto& id : prototypes.ids(category)) {
            if (auto result = read_setting(settings, *prototypes.find(category, id)); !result) return result;
        }
    }
    if (!packs.has_control && settings.textures.empty() && packs.profile_id.empty() && prototypes.total_count() == 0 &&
        settings.media.empty() && dialogue_pack.empty())
        return std::unexpected("Expected menu_label, timing, combat_formula, progression or encounter data");
    if (!dialogue_pack.empty()) {
        auto loaded = load_dialogue_pack(dialogue_layers, {.pack_id = std::move(dialogue_pack), .locale = "en"});
        if (!loaded) return std::unexpected(std::move(loaded.error()));
        settings.dialogue = std::move(*loaded);
    }
    return {};
}

} // namespace

std::expected<CampaignData, std::string> CampaignData::prepare(std::span<const std::string> paths,
                                                               engine::sim::SimWorld& world,
                                                               engine::sim::ModStateSnapshot state) try {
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
