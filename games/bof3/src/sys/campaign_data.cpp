#include "campaign_data.hpp"

#include <openbof3/modding/mod_loader.hpp>

#include "campaign_pack.hpp"

#include <exception>
#include <filesystem>
#include <limits>
#include <utility>
#include <vector>

namespace bof3 {
namespace {
using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;

std::string describe(const ModLoadError& error) {
    auto message = error.message;
    if (!error.validation_issues.empty()) message += " (" + error.validation_issues.front().message + ")";
    return message;
}

std::expected<CampaignData, std::string> read_campaign(const PrototypeRegistry& prototypes) {
    CampaignData settings;
    for (const auto& id : prototypes.ids("menu_label")) {
        const auto text = prototypes.find("menu_label", id)->get_string("text");
        if (!MenuLabels::known(id)) return std::unexpected("Unknown menu label '" + id + "'");
        if (!text || !MenuLabels::fits_classic(id, *text) || !settings.labels.replace(id, *text))
            return std::unexpected("Label '" + id +
                                   "' must fit its window (4 characters for commands, 10 for headings)"
                                   " and use ASCII letters, digits and spaces with at least one letter or digit");
    }
    if (prototypes.count("timing") == 0) {
        if (prototypes.count("menu_label") == 0) return std::unexpected("Expected menu_label or timing data");
        return settings;
    }
    const auto* timing = prototypes.find("timing", "campaign");
    if (!timing || timing->fields.empty() || prototypes.count("timing") != 1)
        return std::unexpected("Expected one timing prototype named campaign with at least one setting");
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
        auto package = std::filesystem::path(path).extension() == ".pk4" ? load_package_from_pk4(path)
                                                                         : load_package_from_directory(path);
        if (!package) return std::unexpected(path + ": " + describe(package.error()));
        if (package->manifest.kind != PackKind::Mod || !package->control_luau.empty())
            return std::unexpected(path + " must be a data mod without a control script");
        packages.push_back(std::move(*package));
    }

    // Data scripts may touch world services. Only publish validated values after
    // all data phases finish, keeping the live scheduler and saves untouched.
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
    if (auto plan = loader.plan_mods(std::move(packages)); !plan) return std::unexpected(describe(plan.error()));
    if (auto data = loader.run_stage1_data(); !data) return std::unexpected(describe(data.error()));
    return read_campaign(loader.prototypes());
} catch (const std::exception& error) {
    return std::unexpected(error.what());
}

} // namespace bof3
