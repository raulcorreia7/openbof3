#include <bof3/types.hpp>
#include <openbof3/modding/mod_runtime.hpp>

#include "sys/campaign_control.hpp"

#include <doctest/doctest.h>
#include <limits>
#include <utility>

namespace {

using namespace engine::core::literals;
using namespace engine::sim;
using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;
using namespace bof3;

PackManifest make_manifest(StrView id) {
    const Str toml =
        "[pack]\nid = \"" + Str(id) + "\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n";
    auto parsed = parse_pack_manifest(toml);
    REQUIRE(parsed.has_value());
    return std::move(*parsed);
}

void start_mod(ModRuntime& runtime, StrView id, StrView control) {
    ModPackage package;
    package.manifest = make_manifest(id);
    package.control_luau = Str(control);
    auto planned = runtime.loader().plan_mods({std::move(package)});
    REQUIRE_MESSAGE(planned.has_value(), (planned ? "" : planned.error().message.c_str()));
    auto data = runtime.loader().run_stage1_data();
    REQUIRE_MESSAGE(data.has_value(), (data ? "" : data.error().message.c_str()));
    auto started = runtime.start_control();
    REQUIRE_MESSAGE(started.has_value(), (started ? "" : started.error().c_str()));
}

TEST_CASE("campaign_control: empty pipelines bypass modulation and unbind leaves foreign callbacks") {
    SimWorld world;
    ModRuntime runtime{world};
    start_mod(runtime, "plain", R"luau(saves.set("ready", "yes"))luau");

    CombatFormulas combat{};
    EncounterPacing encounters{};
    bind_combat_modifier(runtime, combat);
    bind_encounter_modifier(runtime, encounters);
    CHECK(combat.normal_damage_modifier.active());
    CHECK(encounters.distance_modifier.active());
    CHECK(combat.normal_damage_modifier.modulate(37) == 37);
    CHECK(combat.normal_damage_modifier.modulate(0) == 0);
    CHECK(encounters.distance_modifier.modulate(1234u, true) == 1234u);
    CHECK(encounters.distance_modifier.modulate(0u, false) == 0u);

    unbind_combat_modifier(combat);
    unbind_encounter_modifier(encounters);
    CHECK_FALSE(combat.normal_damage_modifier.active());
    CHECK_FALSE(encounters.distance_modifier.active());
    CHECK(combat.normal_damage_modifier.modulate(9) == 9);
    CHECK(encounters.distance_modifier.modulate(9u, true) == 9u);

    CombatFormulas custom{};
    custom.normal_damage_modifier.callbacks.final_damage = [](CombatDamageModifier::Context, i32 damage) noexcept {
        return damage + 1;
    };
    unbind_combat_modifier(custom);
    CHECK(custom.normal_damage_modifier.active());
    CHECK(custom.normal_damage_modifier.modulate(4) == 5);
}

TEST_CASE("campaign_control: typed damage and encounter pipelines expose documented fields and stages") {
    SimWorld world;
    ModRuntime runtime{world};
    start_mod(runtime, "rules", R"luau(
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
    auto& damage_pipe = runtime.world().rules().get_or_create<LuauRuleContext>(StrId{CampaignRulePipelines::damage});
    damage_pipe.add_rule("capture"_id, RuleStage::Resolve, 0,
                         [&](LuauRuleContext& ctx, bool&) { damage_tag = ctx.tag; });
    auto& encounter_pipe =
        runtime.world().rules().get_or_create<LuauRuleContext>(StrId{CampaignRulePipelines::encounter_distance});
    encounter_pipe.add_rule("capture"_id, RuleStage::Resolve, 0, [&](LuauRuleContext& ctx, bool&) {
        encounter_tag = ctx.tag;
        const auto it = ctx.params.find(Str{"running"});
        encounter_running = it != ctx.params.end() ? it->second : -1.0;
    });

    CombatFormulas combat{};
    EncounterPacing encounters{};
    CampaignControl control;
    control.bind(runtime, combat, encounters);
    REQUIRE(control.combat_bound());
    REQUIRE(control.encounter_bound());

    CHECK(combat.normal_damage_modifier.modulate(100) == 220);
    CHECK(damage_tag == "damage");

    CHECK(encounters.distance_modifier.modulate(123u, true) == 130u);
    CHECK(encounter_tag == "encounter");
    CHECK(encounter_running == 1.0);
    CHECK(encounters.distance_modifier.modulate(10u, false) == 17u);
    CHECK(encounter_running == 0.0);

    control.unbind_combat();
    CHECK_FALSE(control.combat_bound());
    CHECK_FALSE(combat.normal_damage_modifier.active());
    CHECK(control.encounter_bound());
    CHECK(encounters.distance_modifier.active());
    control.unbind();
    CHECK_FALSE(control.encounter_bound());
    CHECK_FALSE(encounters.distance_modifier.active());
}

TEST_CASE("campaign_control: script errors leave inputs intact, quarantine, and skip later calls") {
    SimWorld world;
    ModRuntime runtime{world};
    start_mod(runtime, "errors", R"luau(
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
    bind_combat_modifier(runtime, combat);
    bind_encounter_modifier(runtime, encounters);

    CHECK(combat.normal_damage_modifier.modulate(123) == 123);
    auto first = runtime.take_rule_error();
    REQUIRE(first.has_value());
    CHECK(first->message.contains("throws"));
    auto second = runtime.take_rule_error();
    REQUIRE(second.has_value());
    CHECK(second->message.contains("bad_type"));
    CHECK_FALSE(runtime.take_rule_error().has_value());

    CHECK(combat.normal_damage_modifier.modulate(456) == 456);
    CHECK_FALSE(runtime.take_rule_error().has_value());

    CHECK(encounters.distance_modifier.modulate(77u, true) == 77u);
    auto bad_number = runtime.take_rule_error();
    REQUIRE(bad_number.has_value());
    CHECK(bad_number->message.contains("nan_value"));
    CHECK(encounters.distance_modifier.modulate(88u, false) == 88u);
    CHECK_FALSE(runtime.take_rule_error().has_value());

    unbind_combat_modifier(combat);
    unbind_encounter_modifier(encounters);
}

TEST_CASE("campaign_control: results truncate and saturate, and reload keeps the previous rules on failure") {
    SimWorld world;
    ModRuntime runtime{world};
    start_mod(runtime, "alpha", R"luau(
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
    control.bind(runtime, combat, encounters);
    REQUIRE(control.combat_bound());
    REQUIRE(control.encounter_bound());

    CHECK(combat.normal_damage_modifier.modulate(1) == std::numeric_limits<i32>::max());
    CHECK(combat.normal_damage_modifier.modulate(2) == std::numeric_limits<i32>::min());
    CHECK(combat.normal_damage_modifier.modulate(3) == 7);
    CHECK(combat.normal_damage_modifier.modulate(4) == -7);
    CHECK(combat.normal_damage_modifier.modulate(10) == 11);

    CHECK(encounters.distance_modifier.modulate(1u, true) == std::numeric_limits<u32>::max());
    CHECK(encounters.distance_modifier.modulate(2u, true) == 0u);
    CHECK(encounters.distance_modifier.modulate(3u, false) == 12u);
    CHECK(encounters.distance_modifier.modulate(10u, false) == 11u);

    auto reloaded = runtime.loader().reload_control("alpha", R"luau(
        rules.add("bof3.luau_damage_mod", "reloaded", "after", 0, function(value, cancelled)
            return value + 9, cancelled
        end)
        rules.add("bof3.luau_encounter_mod", "reloaded", "after", 0, function(value, cancelled)
            return value + 11, cancelled
        end)
    )luau");
    REQUIRE_MESSAGE(reloaded.has_value(), (reloaded ? "" : reloaded.error().message.c_str()));
    CHECK(combat.normal_damage_modifier.modulate(10) == 19);
    CHECK(encounters.distance_modifier.modulate(10u, true) == 21u);

    auto failed = runtime.loader().reload_control("alpha", R"luau(error("bad reload"))luau");
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().message.contains("bad reload"));
    CHECK(combat.normal_damage_modifier.modulate(10) == 19);
    CHECK(encounters.distance_modifier.modulate(10u, true) == 21u);

    control.unbind();
    {
        CampaignControl scoped;
        scoped.bind(runtime, combat, encounters);
        REQUIRE(scoped.combat_bound());
        REQUIRE(scoped.encounter_bound());
    }
    CHECK_FALSE(combat.normal_damage_modifier.active());
    CHECK_FALSE(encounters.distance_modifier.active());
}

} // namespace
