#include <bof3/types.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>
#include <openbof/modding/mod_runtime.hpp>

#include "fixtures/control_pack.hpp"
#include "sys/campaign_data.hpp"
#include "sys/campaign_mods.hpp"

#include <doctest/doctest.h>
#include <entt/entity/registry.hpp>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace sim;
using namespace openbof::modding;

constexpr std::string_view kBaseDependency = "[dependencies]\n\"bof3.base\" = \"0.1.0\"\n";

using namespace fixtures::control;

std::filesystem::path LabelPack(const std::filesystem::path& root, std::string_view id) {
    const auto directory = root / std::string(id);
    WriteText(directory / "pack.toml", Manifest(id, kBaseDependency));
    WriteText(directory / "data/labels.toml", "[[menu_label]]\nid = \"command.quit\"\ntext = \"Exit\"\n");
    return directory;
}

constexpr std::string_view kControl = R"luau(
    local runs = (tonumber(saves.get("runs")) or 0) + 1
    saves.set("runs", tostring(runs))
    ui.int { id = "power", label = "Power", min = 0, max = 10, step = 1, default = 2,
             on_change = function(v) saves.set("power", tostring(v)) end }
    rules.add("bof3.luau_damage_mod", "boost", "after", 0, function(value, cancelled)
        return value + 5, cancelled
    end)
    rules.add("bof3.luau_encounter_mod", "boost", "after", 0, function(value, cancelled)
        return value + 10, cancelled
    end)
)luau";

constexpr std::string_view kReplacementControl = R"luau(
    local runs = (tonumber(saves.get("runs")) or 0) + 1
    saves.set("runs", tostring(runs))
    ui.int { id = "power", label = "Power", min = 0, max = 10, step = 1, default = 2,
             on_change = function(v) saves.set("power", tostring(v)) end }
    rules.add("bof3.luau_damage_mod", "boost", "after", 0, function(value, cancelled)
        return value + 7, cancelled
    end)
    rules.add("bof3.luau_encounter_mod", "boost", "after", 0, function(value, cancelled)
        return value + 20, cancelled
    end)
)luau";

} // namespace

TEST_CASE("CampaignMods merges restored state, replaces bindings, and cleans up on failure and release") {
    sim::SimWorld world;
    const fixtures::TemporaryDirectory temporary;
    const auto& root = temporary.Path();
    const auto pack = ControlPack(root, "test.mods", kControl, kBaseDependency);
    const std::vector<std::string> paths{pack.string()};

    ModStateSnapshot host;
    host.saves.Set("test.disabled", BytesOf("disabled"));
    host.settings.push_back(ModSetting{"test.disabled", "keep", 42});
    host.settings.push_back(ModSetting{"test.hosted", "extra", 11});
    host.settings.push_back(ModSetting{"test.mods", "power", 6});

    CombatFormulas combat{};
    EncounterPacing encounters{};
    CampaignMods mods;
    auto& ctx = world.Registry().ctx();

    auto loaded = CampaignData::Prepare(paths, world, mods.CandidateState(&host));
    REQUIRE_MESSAGE(loaded.has_value(), (loaded.has_value() ? std::string{} : loaded.error()));
    REQUIRE(loaded->control != nullptr);
    CHECK(CampaignMods::Preflight(loaded->control.get()));
    REQUIRE(mods.Commit(std::move(loaded->control), combat, encounters, ctx));
    REQUIRE(mods.Active());
    REQUIRE(mods.Options() != nullptr);
    CHECK(ctx.find<ModOptions>() == mods.Options());
    REQUIRE(mods.Options()->Rows().size() == 1u);
    CHECK(mods.Options()->Rows()[0].value == 6);
    CHECK(combat.normal_damage_modifier.Modulate(10) == 15);
    CHECK(encounters.distance_modifier.Modulate(10u, true) == 20u);

    mods.PublishSnapshot(host);
    CHECK(SavedText(host, "test.disabled") == "disabled");
    CHECK(SavedText(host, "test.mods").contains("runs"));
    CHECK(FindSetting(host.settings, "test.disabled", "keep")->value == 42);
    CHECK(FindSetting(host.settings, "test.hosted", "extra")->value == 11);
    CHECK(FindSetting(host.settings, "test.mods", "power")->value == 6);

    REQUIRE(mods.Options()->Change(0, 8).has_value());
    host.settings.back().value = 1;
    const ModStateSnapshot merged = mods.CandidateState(&host);
    CHECK(FindSetting(merged.settings, "test.mods", "power")->value == 8);
    CHECK(FindSetting(merged.settings, "test.hosted", "extra")->value == 11);
    CHECK(SavedText(merged, "test.disabled") == "disabled");

    WriteText(pack / "scripts/control.luau", kReplacementControl);
    auto replacement = CampaignData::Prepare(paths, world, merged);
    REQUIRE_MESSAGE(replacement.has_value(), (replacement.has_value() ? std::string{} : replacement.error()));
    REQUIRE(replacement->control != nullptr);
    REQUIRE(mods.Commit(std::move(replacement->control), combat, encounters, ctx));
    CHECK(mods.Options() != nullptr);
    CHECK(ctx.find<ModOptions>() == mods.Options());
    CHECK(mods.Options()->Rows()[0].value == 8);
    CHECK(combat.normal_damage_modifier.Modulate(10) == 17);
    CHECK(encounters.distance_modifier.Modulate(10u, true) == 30u);

    auto* const current = mods.Options();
    {
        auto abandoned = CampaignData::Prepare(paths, world, merged);
        REQUIRE(abandoned);
        REQUIRE(abandoned->control);
        CHECK(abandoned->control->Loader().Stage() == ModLoaderStage::Stage1Frozen);
        CHECK(combat.normal_damage_modifier.Modulate(10) == 17);
    }
    auto vetoed = CampaignData::Prepare(paths, world, merged);
    REQUIRE(vetoed);
    auto veto = mods.Commit(std::move(vetoed->control), combat, encounters, ctx,
                            []() -> std::expected<void, std::string> { return std::unexpected("bad media"); });
    REQUIRE_FALSE(veto);
    CHECK(veto.error() == "bad media");
    CHECK(ctx.find<ModOptions>() == current);
    CHECK(combat.normal_damage_modifier.Modulate(10) == 17);
    CHECK(encounters.distance_modifier.Modulate(10u, true) == 30u);

    const ModStateSnapshot before_failure = mods.CandidateState(&host);
    WriteText(pack / "scripts/control.luau", R"luau(saves.set("partial", "yes") error("control-failed"))luau");
    auto broken = CampaignData::Prepare(paths, world, before_failure);
    REQUIRE(broken.has_value());
    auto rejected = mods.Commit(std::move(broken->control), combat, encounters, ctx);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().contains("control-failed"));
    CHECK(mods.Active());
    CHECK(mods.Options() != nullptr);
    CHECK(ctx.find<ModOptions>() == mods.Options());
    CHECK(combat.normal_damage_modifier.Modulate(10) == 17);
    CHECK(encounters.distance_modifier.Modulate(10u, true) == 30u);

    const ModStateSnapshot preserved = mods.CandidateState(&host);
    const auto labels = LabelPack(root, "test.labels");
    auto data_only = CampaignData::Prepare(std::vector<std::string>{labels.string()}, world, preserved);
    REQUIRE_MESSAGE(data_only.has_value(), (data_only.has_value() ? std::string{} : data_only.error()));
    CHECK(data_only->control == nullptr);
    REQUIRE(mods.Commit(std::move(data_only->control), combat, encounters, ctx));
    CHECK_FALSE(mods.Active());
    CHECK_FALSE(combat.normal_damage_modifier.Active());
    CHECK_FALSE(encounters.distance_modifier.Active());
    CHECK(ctx.find<ModOptions>() == nullptr);
    CHECK(FindSetting(preserved.settings, "test.mods", "power")->value == 8);

    WriteText(pack / "scripts/control.luau", kReplacementControl);
    auto revived = CampaignData::Prepare(paths, world, preserved);
    REQUIRE_MESSAGE(revived.has_value(), (revived.has_value() ? std::string{} : revived.error()));
    REQUIRE(revived->control != nullptr);
    REQUIRE(mods.Commit(std::move(revived->control), combat, encounters, ctx));
    REQUIRE(mods.Options() != nullptr);
    REQUIRE(mods.Options()->Change(0, 9).has_value());
    mods.Release(ctx, &host);
    CHECK_FALSE(mods.Active());
    CHECK_FALSE(combat.normal_damage_modifier.Active());
    CHECK_FALSE(encounters.distance_modifier.Active());
    CHECK(ctx.find<ModOptions>() == nullptr);
    CHECK(FindSetting(host.settings, "test.mods", "power")->value == 9);
    CHECK(SavedText(host, "test.mods").contains("runs"));
    CHECK(SavedText(host, "test.disabled") == "disabled");
}

TEST_CASE("Destroying an active campaign releases borrowed options and formula callbacks") {
    SimWorld world;
    CombatFormulas combat{};
    EncounterPacing encounters{};
    auto& ctx = world.Registry().ctx();
    const fixtures::TemporaryDirectory temporary;
    const auto pack = ControlPack(temporary.Path(), "test.owner", kControl, kBaseDependency);
    const std::vector<std::string> paths{pack.string()};
    {
        CampaignMods mods;
        auto candidate = CampaignData::Prepare(paths, world, {});
        REQUIRE(candidate);
        REQUIRE(mods.Commit(std::move(candidate->control), combat, encounters, ctx));
        REQUIRE(ctx.find<ModOptions>() != nullptr);
        CHECK(combat.normal_damage_modifier.Modulate(10) == 15);
    }
    CHECK(ctx.find<ModOptions>() == nullptr);
    CHECK_FALSE(combat.normal_damage_modifier.Active());
    CHECK_FALSE(encounters.distance_modifier.Active());
}
