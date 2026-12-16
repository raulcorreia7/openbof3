#include "campaign_data.hpp"

#include <openbof3/modding/mod_loader.hpp>

#include "campaign_pack.hpp"

#include <exception>
#include <limits>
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

std::expected<CampaignData, std::string> read_campaign(const PrototypeRegistry& prototypes) {
    CampaignData settings;
    for (const auto& category : prototypes.categories()) {
        if (category == "menu_label" || category == "timing") continue;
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
    const auto* timing = prototypes.find("timing", "campaign");
    if (!timing) {
        if (prototypes.count("menu_label") == 0) return std::unexpected("Expected menu_label or timing data");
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
    packages.reserve(paths.size() + 1);
    packages.emplace_back().manifest = std::move(*base);
    for (const auto& path : paths) {
        if (path.empty()) return std::unexpected("Empty campaign pack path");
        auto package = load_package_from_path(path);
        if (!package) return std::unexpected(path + ": " + describe(package.error()));
        const auto& manifest = package->manifest;
        if (manifest.kind != PackKind::Mod || !package->control_luau.empty())
            return std::unexpected(manifest.id + " must be a data mod without a control script");
        if (!manifest.replaces.empty()) return std::unexpected(manifest.id + " cannot replace another pack");
        if (!package->locale_toml_files.empty())
            return std::unexpected(manifest.id + " contains unsupported campaign locales");
        if (package->data_toml_files.empty() && package->data_luau.empty() && package->data_updates_luau.empty() &&
            package->data_final_fixes_luau.empty())
            return std::unexpected(manifest.id + " has no campaign data");
        packages.push_back(std::move(*package));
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
    if (auto plan = loader.plan_mods(std::move(packages), {1, 0, 0}, foundation::io::package_order::by_request); !plan)
        return std::unexpected(describe(plan.error()));
    if (auto data = loader.run_stage1_data(); !data) return std::unexpected(describe(data.error()));
    return read_campaign(loader.prototypes());
} catch (const std::exception& error) {
    return std::unexpected(error.what());
}

} // namespace bof3
