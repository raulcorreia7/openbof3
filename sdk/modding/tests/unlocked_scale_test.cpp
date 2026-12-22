#include <openbof3/modding/modding.hpp>

#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;

PackManifest must_manifest(StrView toml_src) {
    auto parsed = parse_pack_manifest(toml_src);
    REQUIRE_MESSAGE(parsed.has_value(), (parsed ? "" : parsed.error().message.c_str()));
    return std::move(*parsed);
}

ModPackage make_mod(StrView id, StrView type = "mod", StrView deps_toml = {}) {
    Str toml = "[pack]\nid = \"" + Str(id) + "\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"" +
               Str(type) + "\"\n";
    if (!deps_toml.empty()) toml += Str(deps_toml);
    ModPackage pkg;
    pkg.manifest = must_manifest(toml);
    return pkg;
}

TEST_CASE("unlocked_scale: 1024+ custom prototypes across full two-stage pipeline and topological overrides") {
    engine::sim::SimWorld world;
    TwoStageModLoader loader{world};

    ModPackage base = make_mod("core.base", "base");
    base.data_luau = R"luau(
        local items = {}
        for i = 1, 512 do
            table.insert(items, {
                type = "item",
                id = "item_" .. tostring(i),
                name = "Base Item " .. tostring(i),
                price = i * 3,
                tier = 1,
            })
        end
        data.extend(items)

        local skills = {}
        for i = 1, 160 do
            table.insert(skills, {
                type = "skill",
                id = "skill_" .. tostring(i),
                name = "Base Skill " .. tostring(i),
                ap_cost = (i % 12) + 1,
                power = i * 2.5,
            })
        end
        data.extend(skills)
        assert(data.count("item") == 512)
        assert(data.count("skill") == 160)
    )luau";

    ModPackage expand = make_mod("mod.expand", "mod", "[dependencies]\n\"core.base\" = \"1.0.0\"\n");
    expand.data_luau = R"luau(
        local enemies = {}
        for i = 1, 256 do
            table.insert(enemies, {
                type = "enemy",
                id = "enemy_" .. tostring(i),
                name = "Enemy " .. tostring(i),
                hp = 40 + i * 5,
            })
        end
        data.extend(enemies)

        local relics = {}
        for i = 1, 192 do
            table.insert(relics, {
                type = "relic",
                id = "relic_" .. tostring(i),
                name = "Relic " .. tostring(i),
                charge = i,
            })
        end
        data.extend(relics)
        -- 512 items + 160 skills + 256 enemies + 192 relics = 1120 prototypes.
        assert(data.count("enemy") == 256)
        assert(data.count("relic") == 192)
    )luau";
    expand.data_updates_luau = R"luau(
        assert(data.patch("item", "item_1", { price = 111, tier = 2 }))
        assert(data.patch("item", "item_512", { price = 999, tier = 2 }))
        assert(data.patch("relic", "relic_192", { charge = 500 }))
    )luau";
    expand.data_final_fixes_luau = R"luau(
        assert(data.patch("item", "item_512", { stage_tag = "expand_final" }))
    )luau";

    ModPackage final_mod = make_mod("mod.final", "mod", "[dependencies]\n\"mod.expand\" = \"1.0.0\"\n");
    final_mod.data_updates_luau = R"luau(
        assert(data.patch("item", "item_1", { price = 222, tier = 3 }))
    )luau";
    final_mod.data_final_fixes_luau = R"luau(
        assert(data.patch("item", "item_1", { name = "Final Item 1", finalized = true }))
        local extra = {}
        for i = 1, 32 do
            table.insert(extra, {
                type = "relic",
                id = "final_relic_" .. tostring(i),
                name = "Final Relic " .. tostring(i),
                charge = 1000 + i,
            })
        end
        data.extend(extra)
    )luau";
    final_mod.control_luau = R"luau(
        assert(data.count("item") == 512)
        assert(data.count("skill") == 160)
        assert(data.count("enemy") == 256)
        assert(data.count("relic") == 224)
        assert(not pcall(function() data.remove("item", "item_1") end))
        saves.set("loaded_count", tostring(data.count()))
    )luau";

    // Supply out of order to verify topological dependency sorting.
    auto report = loader.load_all({final_mod, base, expand});
    REQUIRE_MESSAGE(report.has_value(), (report ? "" : report.error().message.c_str()));

    REQUIRE(report->plan.order.size() == 3u);
    CHECK(report->plan.order[0].id == "core.base");
    CHECK(report->plan.order[1].id == "mod.expand");
    CHECK(report->plan.order[2].id == "mod.final");

    CHECK(loader.stage() == ModLoaderStage::Stage2Active);
    CHECK(loader.prototypes().is_frozen());
    CHECK(loader.prototypes().count(PrototypeCategory::Item) == 512u);
    CHECK(loader.prototypes().count(PrototypeCategory::Skill) == 160u);
    CHECK(loader.prototypes().count(PrototypeCategory::Enemy) == 256u);
    CHECK(loader.prototypes().count("relic") == 224u);
    CHECK(loader.prototypes().total_count() == 1152u);
    CHECK(report->stage1.total_prototypes == 1152u);
    CHECK(report->stage1.total_prototypes >= 1024u);

    const Prototype* item_1 = loader.prototypes().find("item", "item_1");
    REQUIRE(item_1 != nullptr);
    CHECK(item_1->source_mod == "core.base");
    CHECK(item_1->get_string("name") == "Final Item 1");
    CHECK(item_1->get_int("price") == 222);
    CHECK(item_1->get_number("tier") == doctest::Approx(3.0));
    CHECK(item_1->get_bool("finalized") == true);
    CHECK(item_1->override_history == std::vector<Str>{"mod.expand", "mod.final"});

    const Prototype* item_512 = loader.prototypes().find("item", "item_512");
    REQUIRE(item_512 != nullptr);
    CHECK(item_512->get_int("price") == 999);
    CHECK(item_512->get_number("tier") == doctest::Approx(2.0));
    CHECK(item_512->get_string("stage_tag") == "expand_final");
    CHECK(item_512->override_history == std::vector<Str>{"mod.expand"});

    const Prototype* relic_192 = loader.prototypes().find("relic", "relic_192");
    REQUIRE(relic_192 != nullptr);
    CHECK(relic_192->source_mod == "mod.expand");
    CHECK(relic_192->get_number("charge") == doctest::Approx(500.0));

    const Prototype* final_relic_32 = loader.prototypes().find("relic", "final_relic_32");
    REQUIRE(final_relic_32 != nullptr);
    CHECK(final_relic_32->source_mod == "mod.final");
    CHECK(final_relic_32->get_number("charge") == doctest::Approx(1032.0));

    const auto saved = world.mod_saves().get("mod.final");
    REQUIRE(saved.has_value());
    const Str saved_text(reinterpret_cast<const char*>(saved->data()), saved->size());
    CHECK(saved_text.contains("1152"));
}

TEST_CASE("unlocked_scale: invalid prototype rolls back Stage 1 transaction with zero partial leaks") {
    engine::sim::SimWorld world;
    TwoStageModLoader loader{world};

    // Baseline valid state published and frozen.
    ModPackage base = make_mod("core.base", "base");
    base.locale_toml_files.emplace_back("en", R"toml(
[ui]
title = "Baseline"
)toml");
    base.data_luau = R"luau(
        data.extend({
            { type = "item", id = "herb", name = "Herb", price = 10 },
        })
    )luau";
    REQUIRE(loader.plan_mods({base}).has_value());
    REQUIRE(loader.run_stage1_data().has_value());
    CHECK(loader.prototypes().total_count() == 1u);
    CHECK(loader.prototypes().is_frozen());

    // Now attempt a multi-mod batch that writes valid data in Stage 1a, mutates saves,
    // and then injects an invalid negative item price in Stage 1b.
    ModPackage staging_base = base;
    staging_base.locale_toml_files.front().second = R"toml(
[ui]
title = "Unpublished"
)toml";
    staging_base.data_luau = R"luau(
        local batch = {
            { type = "item", id = "herb", name = "Herb", price = 10 },
        }
        for i = 1, 100 do
            table.insert(batch, { type = "item", id = "staged_" .. tostring(i), name = "Staged", price = i })
        end
        data.extend(batch)
        saves.set("staged_leak", "must_not_persist")
    )luau";

    ModPackage invalid_mod = make_mod("mod.invalid", "mod", "[dependencies]\n\"core.base\" = \"1.0.0\"\n");
    invalid_mod.data_luau = R"luau(
        data.extend({ { type = "item", id = "partial_item", name = "Partial", price = 5 } })
    )luau";
    invalid_mod.data_updates_luau = R"luau(
        data.patch("item", "herb", { price = -42 })
    )luau";

    ModPackage later_mod = make_mod("mod.later", "mod", "[dependencies]\n\"mod.invalid\" = \"1.0.0\"\n");
    later_mod.data_final_fixes_luau = R"luau(
        data.patch("item", "herb", { name = "Later Override" })
    )luau";

    REQUIRE(loader.plan_mods({later_mod, invalid_mod, staging_base}).has_value());
    const auto failed = loader.run_stage1_data();
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().mod_id == "mod.invalid");
    CHECK(loader.stage() == ModLoaderStage::Planned);

    // Verify previously published frozen state is completely untouched.
    CHECK(loader.prototypes().is_frozen());
    CHECK(loader.prototypes().total_count() == 1u);
    CHECK(loader.prototypes().find("item", "staged_1") == nullptr);
    CHECK(loader.prototypes().find("item", "partial_item") == nullptr);
    const Prototype* herb = loader.prototypes().find("item", "herb");
    REQUIRE(herb != nullptr);
    CHECK(herb->get_int("price") == 10);
    CHECK(herb->get_string("name") == "Herb");
    CHECK(loader.luau().prototypes().find("item", "partial_item") == nullptr);
    REQUIRE(loader.luau().prototypes().find("item", "herb") != nullptr);
    CHECK(loader.luau().prototypes().find("item", "herb")->numbers.at("price") == 10);
    REQUIRE(loader.merged_locale("en").has_value());
    CHECK(loader.merged_locale("en")->contains("Baseline"));
    CHECK_FALSE(world.mod_saves().get("core.base").has_value());
    CHECK_FALSE(world.mod_saves().get("mod.invalid").has_value());

    // Broken cross-reference on a fresh loader must leave zero prototypes committed.
    engine::sim::SimWorld ref_world;
    TwoStageModLoader ref_loader{ref_world};
    ModPackage broken_ref = make_mod("mod.broken_ref", "base");
    broken_ref.data_toml_files.emplace_back("data/world.toml", R"toml(
[[formation]]
id = "ghost_squad"
name = "Ghost Squad"
enemies = ["missing_enemy"]
)toml");
    REQUIRE(ref_loader.plan_mods({broken_ref}).has_value());
    const auto ref_failed = ref_loader.run_stage1_data();
    REQUIRE_FALSE(ref_failed.has_value());
    CHECK(ref_loader.stage() == ModLoaderStage::Planned);
    CHECK(ref_loader.prototypes().total_count() == 0u);
    CHECK_FALSE(ref_loader.prototypes().is_frozen());
}

TEST_CASE("unlocked_scale: strict Luau sandbox isolation and .d.luau type definition emission") {
    engine::sim::SimWorld world;
    TwoStageModLoader loader{world, engine::sim::LuauQuotas{usize{16} * 1024 * 1024, 50'000}};

    // 1. Verify sandboxed globals are stripped inside mod environments.
    auto r_globals = loader.luau().eval_mod_chunk("untrusted", "sandbox_globals", R"luau(
        assert(os == nil, "os must be nil")
        assert(io == nil, "io must be nil")
        assert(dofile == nil, "dofile must be nil")
        assert(loadfile == nil, "loadfile must be nil")
        assert(load == nil, "load must be nil")
        assert(loadstring == nil, "loadstring must be nil")
        assert(collectgarbage == nil, "collectgarbage must be nil")
        assert(debug == nil, "debug must be nil")
    )luau");
    REQUIRE_MESSAGE(r_globals.has_value(), (r_globals ? "" : r_globals.error().message.c_str()));

    // 2. Verify path-traversal require is rejected.
    auto r_require = loader.luau().eval_mod_chunk("untrusted", "sandbox_require", R"luau(
        require("../../etc/passwd")
    )luau");
    CHECK_FALSE(r_require.has_value());

    // 3. Verify runaway loop is terminated cleanly by instruction quota.
    auto r_loop = loader.luau().eval_mod_chunk("untrusted", "sandbox_quota", R"luau(
        local count = 0
        while true do
            count += 1
        end
    )luau");
    REQUIRE_FALSE(r_loop.has_value());
    CHECK(r_loop.error().message.contains("quota"));

    // 4. Verify host remains healthy and emits syntactically valid strict .d.luau definitions.
    ModPackage schema_mod = make_mod("mod.schema", "base");
    schema_mod.data_luau = R"luau(
        data.extend({ { type = "item", id = "charm", name = "Charm", price = 50 } })
    )luau";
    schema_mod.control_luau = R"luau(
        assert(ecs.define_component("RelicAura", { power = "f64", stacks = "i32" }) == true)
    )luau";
    auto loaded = loader.load_all({schema_mod});
    REQUIRE_MESSAGE(loaded.has_value(), (loaded ? "" : loaded.error().message.c_str()));

    const Str dts = engine::sim::LuauHost::emit_dts(world, "Modding SDK");
    CHECK(dts.starts_with("--!strict\n"));
    CHECK(dts.contains("export type RelicAura = {"));
    CHECK(dts.contains("export type DataApi = {"));
    CHECK(dts.contains("export type EcsApi = {"));
    CHECK(dts.contains("export type RulesApi = {"));
    CHECK(dts.contains("export type UiApi = {"));

    const auto parsed = engine::sim::LuauHost::validate_luau_syntax(dts);
    REQUIRE_MESSAGE(parsed.has_value(), (parsed ? "" : parsed.error().message.c_str()));
}

} // namespace
