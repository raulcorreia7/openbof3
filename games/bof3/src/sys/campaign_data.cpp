#include "campaign_data.hpp"

#include <foundation/host/zip_mount.hpp>
#include <openbof3/modding/mod_loader.hpp>

#include "campaign_pack.hpp"

#include <exception>
#include <filesystem>
#include <limits>
#include <map>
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

const std::string& writer(const Prototype& row) {
    return row.override_history.empty() ? row.source_mod : row.override_history.back();
}

std::expected<MountedPackage, std::string> mount_campaign(const std::filesystem::path& path) {
    auto mounted = mount_package_from_path(path);
    if (mounted) return std::move(*mounted);
    const auto error = std::unexpected(describe(mounted.error()));
    if (path.extension() != ".pk4") return error;

    // Enhanced v1 texture archives have no SDK version. Accept only the texture-only manifest.
    auto archive = foundation::host::make_zip_mount(path);
    if (!archive) return error;
    auto root = (*archive)->list("");
    if (!root) return error;
    for (const auto& entry : *root) {
        // Never reinterpret an SDK pack with a broken pack.toml as an Enhanced archive.
        if (entry.name == "pack.toml") return error;
        if (entry.name != "mod.toml" && entry.name != "media" && entry.name != "textures.toml" &&
            entry.name != "profile.toml")
            return error;
    }
    auto file = (*archive)->open("mod.toml");
    if (!file || (*file)->size() > 65536) return error;
    std::string text(static_cast<std::size_t>((*file)->size()), '\0');
    if (!foundation::io::read_exact(**file, 0, std::as_writable_bytes(std::span(text)))) return error;
    const auto mod = toml::parse(text);
    const auto id = mod["id"].value_exact<std::string>();
    const auto name = mod["name"].value_exact<std::string_view>();
    const auto description = mod["description"].value_exact<std::string_view>();
    const auto profile = mod["profile"].value_exact<std::string_view>();
    const auto fields =
        4u + static_cast<unsigned>(mod.contains("description")) + static_cast<unsigned>(mod.contains("profile"));
    if (mod.size() != fields || mod["api_version"].value_exact<std::int64_t>() != 1 || !id ||
        *id != path.stem().string() || !name || name->empty() || mod["textures"].value_exact<bool>() != true ||
        (mod.contains("description") && !description) ||
        (mod.contains("profile") && (!profile || *profile != "profile.toml")))
        return std::unexpected("invalid Enhanced v1 texture manifest: " + error.error());
    MountedPackage result;
    result.package.manifest.id = *id;
    result.package.manifest.version = {1, 0, 0};
    result.package.manifest.sdk_api_version = {1, 0, 0};
    result.assets = std::move(*archive);
    return result;
}

std::expected<CampaignData, std::string> read_campaign(const PrototypeRegistry& prototypes, TexturePack textures) {
    CampaignData settings;
    settings.textures = std::move(textures);
    for (const auto& category : prototypes.categories()) {
        if (category == "menu_label" || category == "timing" || category == "combat_formula" || category == "encounter")
            continue;
        const auto* row = prototypes.find(category, prototypes.ids(category).front());
        return std::unexpected(writer(*row) + ": unsupported campaign category '" + category + "'");
    }
    for (const auto& id : prototypes.ids("menu_label")) {
        const auto& row = *prototypes.find("menu_label", id);
        const auto text = row.get_string("text");
        if (!MenuLabels::known(id)) return std::unexpected(writer(row) + ": unknown menu label '" + id + "'");
        if (!text || !MenuLabels::fits_classic(id, *text) || !settings.labels.replace(id, *text))
            return std::unexpected(writer(row) + ": label '" + id +
                                   "' must fit its window (4 characters for commands, 10 for headings)"
                                   " and use ASCII letters, digits and spaces with at least one letter or digit");
    }
    for (const auto& id : prototypes.ids("timing")) {
        const auto& row = *prototypes.find("timing", id);
        if (id != "campaign" || row.fields.empty())
            return std::unexpected(writer(row) + ": expected timing/campaign with at least one setting");
    }
    for (const auto& id : prototypes.ids("combat_formula")) {
        const auto& row = *prototypes.find("combat_formula", id);
        if (id != "escape") return std::unexpected(writer(row) + ": expected combat_formula/escape");
    }
    if (const auto* row = prototypes.find("combat_formula", "escape")) {
        const auto first = row->get_int("first_attempt");
        const auto second = row->get_int("second_attempt");
        const auto first_low = row->get_int("first_attempt_low_hp");
        const auto second_low = row->get_int("second_attempt_low_hp");
        if (!first || !second || !first_low || !second_low)
            return std::unexpected(writer(*row) + ": expected combat_formula/escape with four escape bonuses");
        const auto cast_bonus = [](std::int64_t value) -> unsigned {
            return value >= 0 && std::cmp_less_equal(value, EscapeBonuses::limit) ? static_cast<unsigned>(value)
                                                                                  : EscapeBonuses::limit + 1u;
        };
        const EscapeBonuses bonuses{cast_bonus(*first), cast_bonus(*second), cast_bonus(*first_low),
                                    cast_bonus(*second_low)};
        if (!bonuses.valid())
            return std::unexpected(writer(*row) + ": escape bonuses must be whole numbers from 0 to 64");
        settings.escape_bonuses = bonuses;
    }
    for (const auto& id : prototypes.ids("encounter")) {
        const auto& row = *prototypes.find("encounter", id);
        if (id != "pacing" || row.fields.empty())
            return std::unexpected(writer(row) + ": expected encounter/pacing with percent from 0 to 400");
    }
    if (const auto* row = prototypes.find("encounter", "pacing")) {
        const auto percent = row->get_int("percent");
        if (!percent || *percent < 0 || *percent > 400)
            return std::unexpected(writer(*row) + ": encounter/pacing.percent must be a whole number from 0 to 400");
        settings.encounter_percent = static_cast<unsigned>(*percent);
    }
    const auto* timing = prototypes.find("timing", "campaign");
    if (!timing) {
        if (settings.textures.empty() && prototypes.count("menu_label") == 0 && !settings.escape_bonuses &&
            prototypes.count("encounter") == 0)
            return std::unexpected("Expected menu_label, timing, combat_formula or encounter data");
        return settings;
    }
    if (auto ticks = timing->get_int("title_banner")) settings.title.banner = static_cast<std::uint32_t>(*ticks);
    if (auto ticks = timing->get_int("title_prompt")) settings.title.prompt = static_cast<std::uint32_t>(*ticks);
    if (auto delay = timing->get_int("repeat_delay")) settings.repeat.delay = static_cast<std::uint32_t>(*delay);
    if (auto interval = timing->get_int("repeat_interval"))
        settings.repeat.interval = static_cast<std::uint32_t>(*interval);
    if (auto duration = timing->get_int("reward_duration"))
        settings.rewards.duration = static_cast<std::uint64_t>(*duration);
    return settings;
}
} // namespace

std::expected<CampaignData, std::string> CampaignData::load(std::span<const std::string> paths) try {
    if (paths.empty()) return CampaignData{};
    auto base = parse_pack_manifest(campaign_pack);
    if (!base) return std::unexpected(base.error().message);
    std::vector<ModPackage> packages;
    std::map<std::string, std::shared_ptr<const foundation::io::mount>> layers;
    packages.reserve(paths.size() + 1);
    packages.emplace_back().manifest = std::move(*base);
    for (const auto& path : paths) {
        if (path.empty()) return std::unexpected("Empty campaign pack path");
        auto mounted = mount_campaign(path);
        if (!mounted) return std::unexpected(path + ": " + mounted.error());
        auto& package = mounted->package;
        const auto& manifest = package.manifest;
        if (manifest.kind != PackKind::Mod || !package.control_luau.empty())
            return std::unexpected(manifest.id + " must be a data mod without a control script");
        if (!manifest.replaces.empty()) return std::unexpected(manifest.id + " cannot replace another pack");
        if (!package.locale_toml_files.empty())
            return std::unexpected(manifest.id + " contains unsupported campaign locales");
        const auto render = mounted->assets->stat("media/render");
        if (render && !render->directory) return std::unexpected(manifest.id + ": expected media/render directory");
        if (package.data_toml_files.empty() && package.data_luau.empty() && package.data_updates_luau.empty() &&
            package.data_final_fixes_luau.empty() && !render)
            return std::unexpected(manifest.id + " has no campaign data");
        layers.emplace(manifest.id, std::move(mounted->assets));
        packages.push_back(std::move(package));
    }

    // The campaign imports frozen data only. No control scripts are attached to the live world.
    engine::sim::SimWorld staging;
    TwoStageModLoader loader(staging);
    constexpr double limit = std::numeric_limits<std::uint32_t>::max();
    loader.prototypes().register_schema(
        {"menu_label", {{"text", PrototypeFieldType::String, true, {}, {}, true, {}}}, false});
    loader.prototypes().register_schema({"timing",
                                         {
                                             {"title_banner", PrototypeFieldType::Int, false, 1, limit, false, {}},
                                             {"title_prompt", PrototypeFieldType::Int, false, 1, limit, false, {}},
                                             {"repeat_delay", PrototypeFieldType::Int, false, 1, limit, false, {}},
                                             {"repeat_interval", PrototypeFieldType::Int, false, 1, limit, false, {}},
                                             {"reward_duration", PrototypeFieldType::Int, false, 0, limit, false, {}},
                                         },
                                         false});
    constexpr double escape_limit = EscapeBonuses::limit;
    loader.prototypes().register_schema(
        {"combat_formula",
         {
             {"first_attempt", PrototypeFieldType::Int, true, 0, escape_limit, false, {}},
             {"second_attempt", PrototypeFieldType::Int, true, 0, escape_limit, false, {}},
             {"first_attempt_low_hp", PrototypeFieldType::Int, true, 0, escape_limit, false, {}},
             {"second_attempt_low_hp", PrototypeFieldType::Int, true, 0, escape_limit, false, {}},
         },
         false});
    loader.prototypes().register_schema(
        {"encounter", {{"percent", PrototypeFieldType::Int, false, 0, 400, false, {}}}, false});
    if (auto plan = loader.plan_mods(std::move(packages), {1, 0, 0}, foundation::io::package_order::by_request); !plan)
        return std::unexpected(describe(plan.error()));
    if (auto data = loader.run_stage1_data(); !data) return std::unexpected(describe(data.error()));
    TexturePack textures;
    for (const auto& pack : loader.plan().order) {
        const auto layer = layers.find(pack.id);
        if (layer == layers.end()) continue;
        if (auto added = textures.add(*layer->second); !added) return std::unexpected(pack.id + ": " + added.error());
    }
    return read_campaign(loader.prototypes(), std::move(textures));
} catch (const std::exception& error) {
    return std::unexpected(error.what());
}

} // namespace bof3
