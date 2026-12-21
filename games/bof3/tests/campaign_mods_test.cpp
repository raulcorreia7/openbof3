#include <bof3/types.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>
#include <openbof3/modding/mod_runtime.hpp>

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
using namespace engine::sim;
using namespace openbof3::sdk::modding;

constexpr std::string_view kBaseDependency = "[dependencies]\n\"bof3.base\" = \"0.1.0\"\n";

using namespace fixtures::control;

std::filesystem::path label_pack(const std::filesystem::path& root, std::string_view id) {
    const auto directory = root / std::string(id);
    write_text(directory / "pack.toml", manifest(id, kBaseDependency));
    write_text(directory / "data/labels.toml", "[[menu_label]]\nid = \"command.quit\"\ntext = \"Exit\"\n");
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
    engine::sim::SimWorld world;
    const fixtures::TemporaryDirectory temporary;
    const auto& root = temporary.path();
    const auto pack = control_pack(root, "test.mods", kControl, kBaseDependency);
    const std::vector<std::string> paths{pack.string()};

    ModStateSnapshot host;
    host.saves.set("test.disabled", bytes_of("disabled"));
    host.settings.push_back(ModSetting{"test.disabled", "keep", 42});
    host.settings.push_back(ModSetting{"test.hosted", "extra", 11});
    host.settings.push_back(ModSetting{"test.mods", "power", 6});

    CombatFormulas combat{};
    EncounterPacing encounters{};
    CampaignMods mods;
    auto& ctx = world.registry().ctx();

    auto loaded = CampaignData::prepare(paths, world, mods.candidate_state(&host));
    REQUIRE_MESSAGE(loaded.has_value(), (loaded.has_value() ? std::string{} : loaded.error()));
    REQUIRE(loaded->control != nullptr);
    CHECK(CampaignMods::preflight(loaded->control.get()));
    REQUIRE(mods.commit(std::move(loaded->control), combat, encounters, ctx));
    REQUIRE(mods.active());
    REQUIRE(mods.options() != nullptr);
    CHECK(ctx.find<ModOptions>() == mods.options());
    REQUIRE(mods.options()->rows().size() == 1u);
    CHECK(mods.options()->rows()[0].value == 6);
    CHECK(combat.normal_damage_modifier.modulate(10) == 15);
    CHECK(encounters.distance_modifier.modulate(10u, true) == 20u);

    mods.publish_snapshot(host);
    CHECK(saved_text(host, "test.disabled") == "disabled");
    CHECK(saved_text(host, "test.mods").contains("runs"));
    CHECK(find_setting(host.settings, "test.disabled", "keep")->value == 42);
    CHECK(find_setting(host.settings, "test.hosted", "extra")->value == 11);
    CHECK(find_setting(host.settings, "test.mods", "power")->value == 6);

    REQUIRE(mods.options()->change(0, 8).has_value());
    host.settings.back().value = 1;
    const ModStateSnapshot merged = mods.candidate_state(&host);
    CHECK(find_setting(merged.settings, "test.mods", "power")->value == 8);
    CHECK(find_setting(merged.settings, "test.hosted", "extra")->value == 11);
    CHECK(saved_text(merged, "test.disabled") == "disabled");

    write_text(pack / "scripts/control.luau", kReplacementControl);
    auto replacement = CampaignData::prepare(paths, world, merged);
    REQUIRE_MESSAGE(replacement.has_value(), (replacement.has_value() ? std::string{} : replacement.error()));
    REQUIRE(replacement->control != nullptr);
    REQUIRE(mods.commit(std::move(replacement->control), combat, encounters, ctx));
    CHECK(mods.options() != nullptr);
    CHECK(ctx.find<ModOptions>() == mods.options());
    CHECK(mods.options()->rows()[0].value == 8);
    CHECK(combat.normal_damage_modifier.modulate(10) == 17);
    CHECK(encounters.distance_modifier.modulate(10u, true) == 30u);

    auto* const current = mods.options();
    {
        auto abandoned = CampaignData::prepare(paths, world, merged);
        REQUIRE(abandoned);
        REQUIRE(abandoned->control);
        CHECK(abandoned->control->loader().stage() == ModLoaderStage::Stage1Frozen);
        CHECK(combat.normal_damage_modifier.modulate(10) == 17);
    }
    auto vetoed = CampaignData::prepare(paths, world, merged);
    REQUIRE(vetoed);
    auto veto = mods.commit(std::move(vetoed->control), combat, encounters, ctx,
                            []() -> std::expected<void, std::string> { return std::unexpected("bad media"); });
    REQUIRE_FALSE(veto);
    CHECK(veto.error() == "bad media");
    CHECK(ctx.find<ModOptions>() == current);
    CHECK(combat.normal_damage_modifier.modulate(10) == 17);
    CHECK(encounters.distance_modifier.modulate(10u, true) == 30u);

    const ModStateSnapshot before_failure = mods.candidate_state(&host);
    write_text(pack / "scripts/control.luau", R"luau(saves.set("partial", "yes") error("control-failed"))luau");
    auto broken = CampaignData::prepare(paths, world, before_failure);
    REQUIRE(broken.has_value());
    auto rejected = mods.commit(std::move(broken->control), combat, encounters, ctx);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().contains("control-failed"));
    CHECK(mods.active());
    CHECK(mods.options() != nullptr);
    CHECK(ctx.find<ModOptions>() == mods.options());
    CHECK(combat.normal_damage_modifier.modulate(10) == 17);
    CHECK(encounters.distance_modifier.modulate(10u, true) == 30u);

    const ModStateSnapshot preserved = mods.candidate_state(&host);
    const auto labels = label_pack(root, "test.labels");
    auto data_only = CampaignData::prepare(std::vector<std::string>{labels.string()}, world, preserved);
    REQUIRE_MESSAGE(data_only.has_value(), (data_only.has_value() ? std::string{} : data_only.error()));
    CHECK(data_only->control == nullptr);
    REQUIRE(mods.commit(std::move(data_only->control), combat, encounters, ctx));
    CHECK_FALSE(mods.active());
    CHECK_FALSE(combat.normal_damage_modifier.active());
    CHECK_FALSE(encounters.distance_modifier.active());
    CHECK(ctx.find<ModOptions>() == nullptr);
    CHECK(find_setting(preserved.settings, "test.mods", "power")->value == 8);

    write_text(pack / "scripts/control.luau", kReplacementControl);
    auto revived = CampaignData::prepare(paths, world, preserved);
    REQUIRE_MESSAGE(revived.has_value(), (revived.has_value() ? std::string{} : revived.error()));
    REQUIRE(revived->control != nullptr);
    REQUIRE(mods.commit(std::move(revived->control), combat, encounters, ctx));
    REQUIRE(mods.options() != nullptr);
    REQUIRE(mods.options()->change(0, 9).has_value());
    mods.release(ctx, &host);
    CHECK_FALSE(mods.active());
    CHECK_FALSE(combat.normal_damage_modifier.active());
    CHECK_FALSE(encounters.distance_modifier.active());
    CHECK(ctx.find<ModOptions>() == nullptr);
    CHECK(find_setting(host.settings, "test.mods", "power")->value == 9);
    CHECK(saved_text(host, "test.mods").contains("runs"));
    CHECK(saved_text(host, "test.disabled") == "disabled");
}

TEST_CASE("Destroying an active campaign releases borrowed options and formula callbacks") {
    SimWorld world;
    CombatFormulas combat{};
    EncounterPacing encounters{};
    auto& ctx = world.registry().ctx();
    const fixtures::TemporaryDirectory temporary;
    const auto pack = control_pack(temporary.path(), "test.owner", kControl, kBaseDependency);
    const std::vector<std::string> paths{pack.string()};
    {
        CampaignMods mods;
        auto candidate = CampaignData::prepare(paths, world, {});
        REQUIRE(candidate);
        REQUIRE(mods.commit(std::move(candidate->control), combat, encounters, ctx));
        REQUIRE(ctx.find<ModOptions>() != nullptr);
        CHECK(combat.normal_damage_modifier.modulate(10) == 15);
    }
    CHECK(ctx.find<ModOptions>() == nullptr);
    CHECK_FALSE(combat.normal_damage_modifier.active());
    CHECK_FALSE(encounters.distance_modifier.active());
}
