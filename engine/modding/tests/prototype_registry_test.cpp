#include <openbof/modding/prototype_registry.hpp>

#include <doctest/doctest.h>
#include <string>
#include <vector>

namespace {

using namespace openbof;
using namespace openbof::modding;

TEST_CASE("prototype_registry: unlimited registration across all core domains without fixed caps") {
    PrototypeRegistry reg;

    // Register 1,500 items, 400 skills, 400 enemies (far exceeding classic 256/byte fixed caps).
    for (i64 i = 0; i < 1500; ++i) {
        Prototype item{};
        item.category = "item";
        item.id = "item_" + std::to_string(i);
        item.source_mod = "base";
        item.Set("name", Str{"Item #" + std::to_string(i)})
            .Set("price", i * 10)
            .Set("max_stack", i64{9999})
            .Set("consumable", true);
        auto handle = reg.RegisterPrototype(std::move(item));
        REQUIRE(handle.has_value());
        CHECK(reg.get(*handle)->id == "item_" + std::to_string(i));
    }

    for (i64 i = 0; i < 400; ++i) {
        Prototype skill{};
        skill.category = "skill";
        skill.id = "skill_" + std::to_string(i);
        skill.source_mod = "base";
        skill.Set("name", Str{"Skill #" + std::to_string(i)})
            .Set("ap_cost", i % 50)
            .Set("power", 1.5 * static_cast<f64>(i));
        REQUIRE(reg.RegisterPrototype(std::move(skill)).has_value());
    }

    for (i64 i = 0; i < 400; ++i) {
        Prototype enemy{};
        enemy.category = "enemy";
        enemy.id = "enemy_" + std::to_string(i);
        enemy.source_mod = "base";
        enemy.Set("name", Str{"Enemy #" + std::to_string(i)})
            .Set("hp", 50 + i * 25)
            .Set("skills", std::vector<Str>{"skill_" + std::to_string(i)})
            .Set("drops", std::vector<Str>{"item_" + std::to_string(i)});
        REQUIRE(reg.RegisterPrototype(std::move(enemy)).has_value());
    }

    Prototype formation{};
    formation.category = "formation";
    formation.id = "ambush_alpha";
    formation.source_mod = "base";
    formation.Set("name", Str{"Alpha Ambush"})
        .Set("enemies", std::vector<Str>{"enemy_0", "enemy_399"})
        .Set("weight", i64{5});
    REQUIRE(reg.RegisterPrototype(std::move(formation)).has_value());

    Prototype area{};
    area.category = "area";
    area.id = "verdant_ridge";
    area.source_mod = "base";
    area.Set("name", Str{"Verdant Ridge"})
        .Set("formations", std::vector<Str>{"ambush_alpha"})
        .Set("encounter_rate", 0.12);
    REQUIRE(reg.RegisterPrototype(std::move(area)).has_value());

    Prototype quest{};
    quest.category = "quest";
    quest.id = "clear_ridge";
    quest.source_mod = "base";
    quest.Set("name", Str{"Clear the Ridge"})
        .Set("stages", std::vector<Str>{"talk", "defeat", "report"})
        .Set("reward_items", std::vector<Str>{"item_1499"})
        .Set("reward_exp", i64{2500});
    REQUIRE(reg.RegisterPrototype(std::move(quest)).has_value());

    Prototype recipe{};
    recipe.category = "recipe";
    recipe.id = "mega_tonic";
    recipe.source_mod = "base";
    recipe.Set("name", Str{"Mega Tonic"})
        .Set("ingredients", std::vector<Str>{"item_0", "item_1"})
        .Set("result", Str{"item_1499"})
        .Set("result_count", i64{2});
    REQUIRE(reg.RegisterPrototype(std::move(recipe)).has_value());

    CHECK(reg.Count(PrototypeCategory::Item) == 1500u);
    CHECK(reg.Count(PrototypeCategory::Skill) == 400u);
    CHECK(reg.Count(PrototypeCategory::Enemy) == 400u);
    CHECK(reg.Count(PrototypeCategory::Formation) == 1u);
    CHECK(reg.Count(PrototypeCategory::Area) == 1u);
    CHECK(reg.Count(PrototypeCategory::Quest) == 1u);
    CHECK(reg.Count(PrototypeCategory::Recipe) == 1u);
    CHECK(reg.TotalCount() == 2304u);

    auto frozen = reg.Freeze();
    REQUIRE(frozen.has_value());
    CHECK(reg.IsFrozen());

    // Stage 2 mutation attempt must be rejected once frozen.
    Prototype late{};
    late.category = "item";
    late.id = "late_item";
    late.Set("name", Str{"Late"});
    CHECK_FALSE(reg.RegisterPrototype(std::move(late)).has_value());
}

TEST_CASE("prototype_registry: validation on load, atomic override rollback, and cross-ref checks") {
    PrototypeRegistry reg;

    // Missing required field ('name') and out-of-range 'hp' must fail.
    Prototype bad_enemy{};
    bad_enemy.category = "enemy";
    bad_enemy.id = "broken_slime";
    bad_enemy.Set("hp", i64{0});
    auto bad_res = reg.RegisterPrototype(std::move(bad_enemy));
    REQUIRE_FALSE(bad_res.has_value());
    CHECK(bad_res.error().size() >= 2u);

    // Register valid enemy.
    Prototype slime{};
    slime.category = "enemy";
    slime.id = "slime";
    slime.source_mod = "base";
    slime.Set("name", Str{"Slime"}).Set("hp", i64{40}).Set("gold", i64{12});
    REQUIRE(reg.RegisterPrototype(std::move(slime)).has_value());

    // Duplicate register_prototype rejected.
    Prototype dup{};
    dup.category = "enemy";
    dup.id = "slime";
    dup.Set("name", Str{"Dup Slime"}).Set("hp", i64{10});
    CHECK_FALSE(reg.RegisterPrototype(std::move(dup)).has_value());

    // Invalid patch (hp = -5) must fail atomically without modifying existing gold or hp.
    PrototypeFieldMap invalid_delta;
    invalid_delta.insert_or_assign("hp", PrototypeValue{i64{-5}});
    invalid_delta.insert_or_assign("gold", PrototypeValue{i64{999}});
    CHECK_FALSE(reg.PatchPrototype("enemy", "slime", invalid_delta, "bad_mod").has_value());

    const Prototype* live = reg.find(PrototypeCategory::Enemy, "slime");
    REQUIRE(live != nullptr);
    CHECK(live->GetInt("hp").value_or(0) == 40);
    CHECK(live->GetInt("gold").value_or(0) == 12);
    CHECK(live->revision == 1u);
    CHECK(live->override_history.empty());

    // Valid patch updates targeted field, preserves siblings, and records override provenance.
    PrototypeFieldMap valid_delta;
    valid_delta.insert_or_assign("hp", PrototypeValue{i64{75}});
    REQUIRE(reg.PatchPrototype("enemy", "slime", valid_delta, "hard_mode").has_value());
    live = reg.find(PrototypeCategory::Enemy, "slime");
    REQUIRE(live != nullptr);
    CHECK(live->GetInt("hp").value_or(0) == 75);
    CHECK(live->GetInt("gold").value_or(0) == 12);
    CHECK(live->revision == 2u);
    REQUIRE(live->override_history.size() == 1u);
    CHECK(live->override_history[0] == "hard_mode");

    // Cross-reference validation catches dangling reference in formation.
    Prototype broken_form{};
    broken_form.category = "formation";
    broken_form.id = "bad_group";
    broken_form.Set("name", Str{"Bad Group"}).Set("enemies", std::vector<Str>{"slime", "missing_dragon"});
    REQUIRE(reg.RegisterPrototype(std::move(broken_form)).has_value());

    auto freeze_err = reg.Freeze();
    REQUIRE_FALSE(freeze_err.has_value());
    REQUIRE(freeze_err.error().size() == 1u);
    CHECK(freeze_err.error()[0].field == "enemies");
    CHECK_FALSE(reg.IsFrozen());
}

TEST_CASE("prototype_registry: TOML loading, overrides, custom categories, and custom validators") {
    PrototypeRegistry reg;

    // Register a strict custom category + custom semantic validator.
    reg.RegisterSchema(PrototypeSchema{
        "relic",
        {
            FieldRule{"name", PrototypeFieldType::String, true, std::nullopt, std::nullopt, true, {}},
            FieldRule{"tier", PrototypeFieldType::Int, true, 1.0, 5.0, false, {}},
        },
        false,
    });
    reg.RegisterValidator("relic", [](const Prototype& p, std::vector<ValidationIssue>& out) {
        if (p.GetInt("tier").value_or(0) == 5 && !p.id.starts_with("mythic_")) {
            out.push_back(ValidationIssue{ValidationSeverity::Error, p.category, p.id, "id",
                                          "tier 5 relics must use 'mythic_' prefix"});
        }
    });

    const StrView base_toml = R"toml(
[[item]]
id = "herb"
name = "Healing Herb"
price = 10
consumable = true

[[item]]
id = "salve"
name = "Herbal Salve"
price = 50
consumable = true

[[recipe]]
id = "brew_salve"
name = "Brew Salve"
ingredients = ["herb", "herb"]
result = "salve"
result_count = 1

[[relic]]
id = "mythic_crest"
name = "Crest of Dawn"
tier = 5
)toml";

    auto loaded = reg.LoadToml(base_toml, "base_mod");
    REQUIRE(loaded.has_value());
    CHECK(*loaded == 4u);

    const auto duplicate = reg.LoadToml(R"toml(
[[relic]]
id = "crest"
name = "First"
tier = 1
[[relic]]
id = "crest"
name = "Second"
tier = 2
[override.item.herb]
price = 99
)toml",
                                        "ambiguous");
    REQUIRE_FALSE(duplicate.has_value());
    REQUIRE(duplicate.error().size() == 1);
    CHECK(duplicate.error().front().id == "crest");
    CHECK(reg.find("relic", "crest") == nullptr);
    CHECK(reg.find("item", "herb")->GetInt("price") == 10);

    const StrView table_override_toml = R"toml(
[override.item.herb]
price = 25
)toml";

    const StrView list_override_toml = R"toml(
[[override]]
category = "recipe"
id = "brew_salve"
result_count = 3
)toml";

    auto patched_a = reg.LoadToml(table_override_toml, "rebalance_mod");
    REQUIRE(patched_a.has_value());
    CHECK(*patched_a == 1u);
    auto patched_b = reg.LoadToml(list_override_toml, "rebalance_mod");
    REQUIRE(patched_b.has_value());
    CHECK(*patched_b == 1u);
    CHECK(reg.find("item", "herb")->GetInt("price").value_or(0) == 25);
    CHECK(reg.find("recipe", "brew_salve")->GetInt("result_count").value_or(0) == 3);

    // Invalid TOML batch (violates custom validator) must fail atomically without adding valid siblings.
    const StrView bad_batch = R"toml(
[[relic]]
id = "plain_ring"
name = "Plain Ring"
tier = 1

[[relic]]
id = "illegal_tier5"
name = "Illegal Relic"
tier = 5
)toml";
    CHECK_FALSE(reg.LoadToml(bad_batch, "bad_mod").has_value());
    CHECK(reg.find("relic", "plain_ring") == nullptr);

    REQUIRE(reg.Freeze().has_value());
}

TEST_CASE("prototype_registry: borrowed lookup keys respect each view's length") {
    PrototypeRegistry registry;
    constexpr StrView kCategory = "training.disciplines";
    constexpr StrView kId = "apprenticeship.primary";
    constexpr StrView kEy = "training.sessions.completed";
    Prototype course;
    course.category = kCategory;
    course.id = kId;
    course.Set(Str(kEy), i64{42});
    const auto handle = registry.RegisterPrototype(std::move(course));
    REQUIRE(handle);

    const auto* row = registry.find(StrView{"training.disciplines/"}.substr(0, kCategory.size()),
                                    StrView{"apprenticeship.primary/"}.substr(0, kId.size()));
    REQUIRE(row);
    CHECK(row == registry.get(*handle));
    CHECK(row->GetInt(StrView{"training.sessions.completed/"}.substr(0, kEy.size())) == 42);
    CHECK_FALSE(row->HasField("training.sessions.completed/"));
    CHECK_FALSE(registry.find(kCategory, "apprenticeship.primary/"));
}

TEST_CASE("prototype_registry: batch edits validate once, keep handles and commit together") {
    PrototypeRegistry registry;
    REQUIRE(registry.LoadToml("[[item]]\nid='tea'\nname='Tea'\nprice=6", "initial"));
    const auto tea = registry.HandleOf("item", "tea");
    REQUIRE(tea.Valid());
    std::vector<Str> validated;
    registry.RegisterValidator("item", [&](const Prototype& row, auto& errors) {
        validated.push_back(row.id);
        if (row.id == "spoiled") errors.push_back({ValidationSeverity::Error, "item", row.id, {}, "rejected"});
    });
    const auto added = registry.LoadToml(R"(
[[item]]
id = "leaf"
name = "Leaf"
[[override]]
category = "item"
id = "tea"
price = 7
[override_again]
)",
                                         "broken");
    CHECK_FALSE(added);
    CHECK(validated.empty());

    const auto updated = registry.LoadToml(R"(
[[item]]
id = "leaf"
name = "Leaf"
[override.item.tea]
price = 7
[override.item.leaf]
price = 8
)",
                                           "next");
    REQUIRE(updated);
    CHECK(*updated == 3);
    CHECK(validated.size() == 3);
    REQUIRE(registry.get(tea));
    CHECK(registry.get(tea)->GetInt("price") == 7);
    CHECK(registry.get(tea)->revision == 2);
    CHECK(registry.get(tea)->source_mod == "initial");
    CHECK(registry.get(tea)->override_history == std::vector<Str>{"next"});
    const auto* leaf = registry.find("item", "leaf");
    REQUIRE(leaf);
    CHECK(leaf->GetInt("price") == 8);
    CHECK(leaf->revision == 2);

    PrototypeBatch rejected;
    Prototype bad;
    bad.category = "item";
    bad.id = "spoiled";
    bad.Set("name", Str{"Spoiled"});
    rejected.definitions.push_back(std::move(bad));
    rejected.patches.push_back({"item", "tea", "last", {{"price", i64{12}}}});
    rejected.patches.push_back({"item", "missing", "last", {}});
    auto result = registry.Apply(std::move(rejected));
    REQUIRE_FALSE(result);
    CHECK(result.error().size() == 2);
    CHECK_FALSE(registry.find("item", "spoiled"));
    CHECK(registry.get(tea)->GetInt("price") == 7);
    CHECK(registry.get(tea)->revision == 2);
    REQUIRE(registry.Freeze());
    CHECK_FALSE(registry.Apply({}));
}

} // namespace
