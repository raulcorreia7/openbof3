#include <bof3/types.hpp>
#include <openbof/modding/mod_runtime.hpp>

#include "sys/campaign_control.hpp"

#include <doctest/doctest.h>
#include <limits>
#include <utility>

namespace {

using namespace core::literals;
using namespace sim;
using namespace openbof;
using namespace openbof::modding;
using namespace bof3;

PackManifest MakeManifest(StrView id) {
    const Str toml =
        "[pack]\nid = \"" + Str(id) + "\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n";
    auto parsed = ParsePackManifest(toml);
    REQUIRE(parsed.has_value());
    return std::move(*parsed);
}

void StartMod(ModRuntime& runtime, StrView id, StrView control) {
    ModPackage package;
    package.manifest = MakeManifest(id);
    package.control_luau = Str(control);
    auto planned = runtime.Loader().PlanMods({std::move(package)});
    REQUIRE_MESSAGE(planned.has_value(), (planned ? "" : planned.error().message.c_str()));
    auto data = runtime.Loader().RunStage1Data();
    REQUIRE_MESSAGE(data.has_value(), (data ? "" : data.error().message.c_str()));
    auto started = runtime.StartControl();
    REQUIRE_MESSAGE(started.has_value(), (started ? "" : started.error().c_str()));
}

TEST_CASE("campaign_control: empty pipelines bypass modulation and unbind leaves foreign callbacks") {
    SimWorld world;
    ModRuntime runtime{world};
    StartMod(runtime, "plain", R"luau(saves.set("ready", "yes"))luau");

    CombatFormulas combat{};
    EncounterPacing encounters{};
    BindCombatModifier(runtime, combat);
    BindEncounterModifier(runtime, encounters);
    CHECK(combat.normal_damage_modifier.Active());
    CHECK(encounters.distance_modifier.Active());
    CHECK(combat.normal_damage_modifier.Modulate(37) == 37);
    CHECK(combat.normal_damage_modifier.Modulate(0) == 0);
    CHECK(encounters.distance_modifier.Modulate(1234u, true) == 1234u);
    CHECK(encounters.distance_modifier.Modulate(0u, false) == 0u);

    UnbindCombatModifier(combat);
    UnbindEncounterModifier(encounters);
    CHECK_FALSE(combat.normal_damage_modifier.Active());
    CHECK_FALSE(encounters.distance_modifier.Active());
    CHECK(combat.normal_damage_modifier.Modulate(9) == 9);
    CHECK(encounters.distance_modifier.Modulate(9u, true) == 9u);

    CombatFormulas custom{};
    custom.normal_damage_modifier.callbacks.final_damage = [](CombatDamageModifier::Context, i32 damage) noexcept {
        return damage + 1;
    };
    UnbindCombatModifier(custom);
    CHECK(custom.normal_damage_modifier.Active());
    CHECK(custom.normal_damage_modifier.Modulate(4) == 5);
}

TEST_CASE("campaign_control: typed damage and encounter pipelines expose documented fields and stages") {
    SimWorld world;
    ModRuntime runtime{world};
    StartMod(runtime, "rules", R"luau(
        rules.add("bof3.luau_damage_mod", "before_bonus", "before", 5, function(value, cancelled)
            return value + 10, cancelled
        end)
        rules.add("bof3.luau_damage_mod", "after_double", "after", 10, function(value, cancelled)
            return value * 2, cancelled
        end)
        rules.add("bof3.luau_encounter_mod", "after_bonus", "after", 10, function(value, cancelled)
            return value + 7, cancelled
        end)
    )luau");

    Str damage_tag;
    Str encounter_tag;
    f64 encounter_running = -1.0;
    auto& damage_pipe = runtime.World().Rules().GetOrCreate<LuauRuleContext>(StrID{CampaignRulePipelines::kDamage});
    damage_pipe.AddRule("capture"_id, RuleStage::Resolve, 0,
                        [&](LuauRuleContext& ctx, bool&) { damage_tag = ctx.tag; });
    auto& encounter_pipe =
        runtime.World().Rules().GetOrCreate<LuauRuleContext>(StrID{CampaignRulePipelines::kEncounterDistance});
    encounter_pipe.AddRule("capture"_id, RuleStage::Resolve, 0, [&](LuauRuleContext& ctx, bool&) {
        encounter_tag = ctx.tag;
        const auto it = ctx.params.find(Str{"running"});
        encounter_running = it != ctx.params.end() ? it->second : -1.0;
    });

    CombatFormulas combat{};
    EncounterPacing encounters{};
    CampaignControl control;
    control.Bind(runtime, combat, encounters);
    REQUIRE(control.CombatBound());
    REQUIRE(control.EncounterBound());

    CHECK(combat.normal_damage_modifier.Modulate(100) == 220);
    CHECK(damage_tag == "damage");

    CHECK(encounters.distance_modifier.Modulate(123u, true) == 130u);
    CHECK(encounter_tag == "encounter");
    CHECK(encounter_running == 1.0);
    CHECK(encounters.distance_modifier.Modulate(10u, false) == 17u);
    CHECK(encounter_running == 0.0);

    control.UnbindCombat();
    CHECK_FALSE(control.CombatBound());
    CHECK_FALSE(combat.normal_damage_modifier.Active());
    CHECK(control.EncounterBound());
    CHECK(encounters.distance_modifier.Active());
    control.Unbind();
    CHECK_FALSE(control.EncounterBound());
    CHECK_FALSE(encounters.distance_modifier.Active());
}

TEST_CASE("campaign_control: script errors leave inputs intact, quarantine, and skip later calls") {
    SimWorld world;
    ModRuntime runtime{world};
    StartMod(runtime, "errors", R"luau(
        rules.add("bof3.luau_damage_mod", "throws", "after", 0, function(value, cancelled)
            error("damage exploded")
        end)
        rules.add("bof3.luau_damage_mod", "bad_type", "after", 1, function(value, cancelled)
            return "oops", cancelled
        end)
        rules.add("bof3.luau_encounter_mod", "nan_value", "after", 0, function(value, cancelled)
            return 0 / 0, cancelled
        end)
    )luau");

    CombatFormulas combat{};
    EncounterPacing encounters{};
    BindCombatModifier(runtime, combat);
    BindEncounterModifier(runtime, encounters);

    CHECK(combat.normal_damage_modifier.Modulate(123) == 123);
    auto first = runtime.TakeRuleError();
    REQUIRE(first.has_value());
    CHECK(first->message.contains("throws"));
    auto second = runtime.TakeRuleError();
    REQUIRE(second.has_value());
    CHECK(second->message.contains("bad_type"));
    CHECK_FALSE(runtime.TakeRuleError().has_value());

    CHECK(combat.normal_damage_modifier.Modulate(456) == 456);
    CHECK_FALSE(runtime.TakeRuleError().has_value());

    CHECK(encounters.distance_modifier.Modulate(77u, true) == 77u);
    auto bad_number = runtime.TakeRuleError();
    REQUIRE(bad_number.has_value());
    CHECK(bad_number->message.contains("nan_value"));
    CHECK(encounters.distance_modifier.Modulate(88u, false) == 88u);
    CHECK_FALSE(runtime.TakeRuleError().has_value());

    UnbindCombatModifier(combat);
    UnbindEncounterModifier(encounters);
}

TEST_CASE("campaign_control: results truncate and saturate, and reload keeps the previous rules on failure") {
    SimWorld world;
    ModRuntime runtime{world};
    StartMod(runtime, "alpha", R"luau(
        rules.add("bof3.luau_damage_mod", "limits", "after", 0, function(value, cancelled)
            if value == 1 then return 1e30, cancelled end
            if value == 2 then return -1e30, cancelled end
            if value == 3 then return 7.9, cancelled end
            if value == 4 then return -7.9, cancelled end
            return value + 1, cancelled
        end)
        rules.add("bof3.luau_encounter_mod", "limits", "after", 0, function(value, cancelled)
            if value == 1 then return 1e30, cancelled end
            if value == 2 then return -3.5, cancelled end
            if value == 3 then return 12.9, cancelled end
            return value + 1, cancelled
        end)
    )luau");

    CombatFormulas combat{};
    EncounterPacing encounters{};
    CampaignControl control;
    control.Bind(runtime, combat, encounters);
    REQUIRE(control.CombatBound());
    REQUIRE(control.EncounterBound());

    CHECK(combat.normal_damage_modifier.Modulate(1) == std::numeric_limits<i32>::max());
    CHECK(combat.normal_damage_modifier.Modulate(2) == std::numeric_limits<i32>::min());
    CHECK(combat.normal_damage_modifier.Modulate(3) == 7);
    CHECK(combat.normal_damage_modifier.Modulate(4) == -7);
    CHECK(combat.normal_damage_modifier.Modulate(10) == 11);

    CHECK(encounters.distance_modifier.Modulate(1u, true) == std::numeric_limits<u32>::max());
    CHECK(encounters.distance_modifier.Modulate(2u, true) == 0u);
    CHECK(encounters.distance_modifier.Modulate(3u, false) == 12u);
    CHECK(encounters.distance_modifier.Modulate(10u, false) == 11u);

    auto reloaded = runtime.Loader().ReloadControl("alpha", R"luau(
        rules.add("bof3.luau_damage_mod", "reloaded", "after", 0, function(value, cancelled)
            return value + 9, cancelled
        end)
        rules.add("bof3.luau_encounter_mod", "reloaded", "after", 0, function(value, cancelled)
            return value + 11, cancelled
        end)
    )luau");
    REQUIRE_MESSAGE(reloaded.has_value(), (reloaded ? "" : reloaded.error().message.c_str()));
    CHECK(combat.normal_damage_modifier.Modulate(10) == 19);
    CHECK(encounters.distance_modifier.Modulate(10u, true) == 21u);

    auto failed = runtime.Loader().ReloadControl("alpha", R"luau(error("bad reload"))luau");
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().message.contains("bad reload"));
    CHECK(combat.normal_damage_modifier.Modulate(10) == 19);
    CHECK(encounters.distance_modifier.Modulate(10u, true) == 21u);

    control.Unbind();
    {
        CampaignControl scoped;
        scoped.Bind(runtime, combat, encounters);
        REQUIRE(scoped.CombatBound());
        REQUIRE(scoped.EncounterBound());
    }
    CHECK_FALSE(combat.normal_damage_modifier.Active());
    CHECK_FALSE(encounters.distance_modifier.Active());
}

} // namespace
