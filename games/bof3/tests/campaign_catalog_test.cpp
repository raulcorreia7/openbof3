#include <bof3/character_stats.hpp>
#include <bof3/types.hpp>
#include <openbof3/modding/mod_loader.hpp>
#include <openbof3/modding/package_host.hpp>
#include <openbof3/modding/prototype_luau.hpp>

#include "fixtures/control_pack.hpp"
#include "sys/campaign_catalog.hpp"

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;

std::filesystem::path astral_pack() {
#ifdef PACKS_DIR
    return std::filesystem::path{PACKS_DIR} / "astral";
#else
    return std::filesystem::path{__FILE__}.parent_path() / ".." / "packs" / "astral";
#endif
}

ModPackage base_package() {
    ModPackage base;
    auto manifest = parse_pack_manifest(R"toml(
[pack]
id = "bof3.base"
version = "0.1.0"
requires_sdk = "1.0.0"
type = "base"
)toml");
    REQUIRE(manifest.has_value());
    base.manifest = std::move(*manifest);
    return base;
}

} // namespace

TEST_CASE("campaign catalog imports astral Stage 1 master, dragon gene and party members uncapped") {
    auto mounted = mount_package_from_path(astral_pack());
    REQUIRE_MESSAGE(mounted.has_value(), (mounted.has_value() ? "" : mounted.error().message.c_str()));

    engine::sim::SimWorld world;
    TwoStageModLoader loader(world);
    register_campaign_catalog_schemas(loader.prototypes());
    auto plan = loader.plan_mods({base_package(), std::move(mounted->package)});
    REQUIRE_MESSAGE(plan.has_value(), (plan.has_value() ? "" : plan.error().message.c_str()));
    auto stage1 = loader.run_stage1_data();
    REQUIRE_MESSAGE(stage1.has_value(), (stage1.has_value() ? "" : stage1.error().message.c_str()));

    auto from_registry = import_campaign_catalog(loader.prototypes());
    REQUIRE_MESSAGE(from_registry.has_value(), ("registry import failed"));
    auto from_db = import_campaign_catalog(loader.luau().prototypes());
    REQUIRE_MESSAGE(from_db.has_value(), ("PrototypeDb import failed"));

    for (const auto* catalog : {&*from_registry, &*from_db}) {
        REQUIRE(catalog->masters.size() == 1u);
        const Master& master = catalog->masters.front();
        CHECK(master.id == "astral");
        CHECK(master.display_name() == "astral");
        CHECK(master.hp_mod == 10);
        CHECK(master.pwr_mod == 3);
        CHECK(master.ap_mod == 0);
        REQUIRE(master.milestones.size() == 1u);
        CHECK(master.milestones.front().level == 5);
        CHECK(master.milestones.front().skill == 9001);

        REQUIRE(catalog->dragon_genes.size() == 1u);
        const DragonGene& gene = catalog->dragon_genes.front();
        CHECK(gene.id == "aurora");
        CHECK(gene.display_name() == "aurora");
        CHECK(gene.hp_mult == doctest::Approx(2.5));
        CHECK(gene.pwr_mult == doctest::Approx(3.0));
        CHECK(gene.def_mult == doctest::Approx(1.0));
        CHECK(gene.skills.empty());
        CHECK(gene.resistances.empty());

        REQUIRE(catalog->party_members.size() == 6u);
        for (usize i = 0u; i < 6u; ++i) {
            const PartyMemberPrototype& member = catalog->party_members[i];
            CHECK(member.id == "star_" + std::to_string(i + 1u));
            REQUIRE(member.master.has_value());
            CHECK(*member.master == "astral");
            REQUIRE(member.level.has_value());
            CHECK(*member.level == (i == 0u ? 500 : 12));
            CHECK(member.exp == 0);
        }
        CHECK(catalog->find_party_member("star_1") != nullptr);
        CHECK(catalog->find_master("missing") == nullptr);

        // Retail byte fields cannot hold level 500 or skill 9001; multipliers drive stats past 255.
        CHECK(catalog->party_members.front().level.value() > 255);
        CHECK(master.milestones.front().skill > 255);
        CharacterStats stats{.hp = 200, .strength = 100};
        stats.hp = static_cast<i64>(static_cast<f64>(stats.hp) * gene.hp_mult);
        stats.strength = static_cast<i64>(static_cast<f64>(stats.strength) * gene.pwr_mult);
        CHECK(stats.hp == 500);
        CHECK(stats.strength == 300);
        CHECK(stats.hp > 255);
        CHECK(stats.strength > 255);
    }
}

TEST_CASE("campaign catalog seeds retail rows for data.patch and merges mod rows into the content catalog") {
    engine::sim::PrototypeDb existing;
    engine::sim::PrototypeRecord bunyan{};
    bunyan.category = "master";
    bunyan.id = "bunyan";
    bunyan.strings["name"] = "Bunyan";
    bunyan.numbers["index"] = 0;
    bunyan.numbers["hp_mod"] = 2;
    bunyan.numbers["intel_mod"] = -3;
    bunyan.numbers["milestone_level"] = 2;
    bunyan.numbers["milestone_skill"] = 20;
    bunyan.numbers["milestone_level_1"] = 5;
    bunyan.numbers["milestone_skill_1"] = 21;
    bunyan.numbers["milestone_level_2"] = 8;
    bunyan.numbers["milestone_skill_2"] = 22;
    bunyan.numbers["milestone_level_3"] = 10;
    bunyan.numbers["milestone_skill_3"] = 23;
    existing.upsert(bunyan);

    engine::sim::PrototypeRecord question{};
    question.category = "dragon_gene";
    question.id = "question";
    question.strings["name"] = "???";
    question.strings["description"] = "When spliced...?";
    question.numbers["index"] = 13;
    question.numbers["ap_cost"] = 8;
    question.flags["base"] = true;
    question.numbers["resistance_2"] = 5;
    question.numbers["skill_0"] = 120;
    existing.upsert(question);

    engine::sim::SimWorld world;
    TwoStageModLoader loader(world);
    register_campaign_catalog_schemas(loader.prototypes());
    auto seeded = seed_campaign_catalog(existing, loader.prototypes());
    REQUIRE_MESSAGE(seeded.has_value(), ("seed failed"));
    CHECK(loader.prototypes().find("master", "bunyan") != nullptr);
    CHECK(loader.prototypes().find("dragon_gene", "question") != nullptr);

    // data.patch works on a seeded retail row when the registry is exported to the Stage 1 VM.
    engine::sim::LuauHost data(world);
    export_to_luau_db(loader.prototypes(), data.prototypes());
    const std::array<engine::sim::ModScriptSet, 1> scripts{engine::sim::ModScriptSet{
        "mod.patch",
        R"luau(data.patch("master", "bunyan", { hp_mod = 300, milestone_level_4 = 20, milestone_skill_4 = 9002 }))luau",
        {},
        {},
        {},
    }};
    auto patched_run = data.run_stage1_data(scripts);
    REQUIRE_MESSAGE(patched_run.has_value(), (patched_run.has_value() ? "" : patched_run.error().message.c_str()));
    auto patched = import_campaign_catalog(data.prototypes());
    REQUIRE_MESSAGE(patched.has_value(), ("patched import failed"));
    REQUIRE(patched->masters.size() == 1u);
    CHECK(patched->masters.front().hp_mod == 300);
    CHECK(patched->masters.front().intel_mod == -3);
    REQUIRE(patched->masters.front().milestones.size() == 5u);
    CHECK(patched->masters.front().milestones.back().level == 20);
    CHECK(patched->masters.front().milestones.back().skill == 9002);
    REQUIRE(patched->dragon_genes.size() == 1u);
    REQUIRE(patched->dragon_genes.front().resistances.size() == 1u);
    CHECK(patched->dragon_genes.front().resistances.front().element == 2);
    CHECK(patched->dragon_genes.front().resistances.front().rank == 5);

    auto mounted = mount_package_from_path(astral_pack());
    REQUIRE(mounted.has_value());
    engine::sim::SimWorld astral_world;
    TwoStageModLoader astral_loader(astral_world);
    register_campaign_catalog_schemas(astral_loader.prototypes());
    auto plan = astral_loader.plan_mods({base_package(), std::move(mounted->package)});
    REQUIRE(plan.has_value());
    auto stage1 = astral_loader.run_stage1_data();
    REQUIRE_MESSAGE(stage1.has_value(), (stage1.has_value() ? "" : stage1.error().message.c_str()));

    engine::sim::PrototypeDb merged = existing;
    const usize merged_rows = merge_campaign_catalog(astral_loader.prototypes(), merged);
    CHECK(merged_rows == 8u);
    CHECK(merged.find("master", "bunyan") != nullptr);
    CHECK(merged.find("master", "astral") != nullptr);
    CHECK(merged.find("dragon_gene", "question") != nullptr);
    CHECK(merged.find("dragon_gene", "aurora") != nullptr);
    auto combined = import_campaign_catalog(merged);
    REQUIRE_MESSAGE(combined.has_value(), ("merged import failed"));
    CHECK(combined->masters.size() == 2u);
    CHECK(combined->dragon_genes.size() == 2u);
    CHECK(combined->party_members.size() == 6u);
    REQUIRE(combined->find_master("astral") != nullptr);
    CHECK(combined->find_master("astral")->hp_mod == 10);
    CHECK(combined->find_dragon_gene("question")->ap_cost == 8);
    CHECK(combined->find_dragon_gene("aurora")->pwr_mult == doctest::Approx(3.0));
}

TEST_CASE("campaign catalog rejects malformed prototypes and schema type violations") {
    engine::sim::PrototypeDb db;
    engine::sim::PrototypeRecord wide{};
    wide.category = "master";
    wide.id = "wide";
    wide.numbers["hp_mod"] = 300;
    wide.numbers["pwr_mod"] = -260;
    wide.numbers["milestone_level"] = 250;
    wide.numbers["milestone_skill"] = 9001;
    db.upsert(wide);
    auto accepted = import_campaign_catalog(db);
    REQUIRE(accepted.has_value());
    CHECK(accepted->masters.front().hp_mod == 300);
    CHECK(accepted->masters.front().pwr_mod == -260);
    CHECK(accepted->masters.front().milestones.front().level == 250);
    CHECK(accepted->masters.front().milestones.front().skill == 9001);

    engine::sim::PrototypeRecord bad_master{};
    bad_master.category = "master";
    bad_master.id = "bad_master";
    bad_master.strings["hp_mod"] = "ten";
    bad_master.numbers["milestone_level"] = 3;
    bad_master.numbers["milestone_level_2"] = 4;
    db.upsert(bad_master);

    engine::sim::PrototypeRecord bad_gene{};
    bad_gene.category = "dragon_gene";
    bad_gene.id = "bad_gene";
    bad_gene.numbers["hp_mult"] = std::numeric_limits<f64>::infinity();
    bad_gene.numbers["ap_cost"] = -1;
    bad_gene.numbers["skill_1"] = 131;
    db.upsert(bad_gene);

    engine::sim::PrototypeRecord bad_member{};
    bad_member.category = "party_member";
    bad_member.id = "bad_member";
    bad_member.strings["master"] = "";
    bad_member.numbers["level"] = 1.5;
    bad_member.numbers["exp"] = -5;
    db.upsert(bad_member);

    auto rejected = import_campaign_catalog(db);
    REQUIRE_FALSE(rejected.has_value());
    const auto has_issue = [&](StrView category, StrView field) {
        return std::ranges::any_of(rejected.error(), [&](const ValidationIssue& issue) {
            return StrView{issue.category} == category && StrView{issue.field} == field;
        });
    };
    CHECK(has_issue("master", "hp_mod"));
    CHECK(has_issue("master", "milestone_skill"));
    CHECK(has_issue("dragon_gene", "hp_mult"));
    CHECK(has_issue("dragon_gene", "ap_cost"));
    CHECK(has_issue("dragon_gene", "skill_1"));
    CHECK(has_issue("party_member", "master"));
    CHECK(has_issue("party_member", "level"));
    CHECK(has_issue("party_member", "exp"));

    engine::sim::SimWorld world;
    TwoStageModLoader loader(world);
    register_campaign_catalog_schemas(loader.prototypes());
    ModPackage bad = base_package();
    bad.manifest.id = "test.bad_schema";
    bad.manifest.kind = PackKind::Mod;
    bad.data_luau = R"(data.extend({{type="party_member", id="bad", level=1.5}}))";
    REQUIRE(loader.plan_mods({bad}).has_value());
    auto stage1 = loader.run_stage1_data();
    CHECK_FALSE(stage1.has_value());
    CHECK(stage1.error().message.contains("Stage 1 Luau prototype validation failed"));
}

TEST_CASE("campaign catalog rejects duplicate milestones and duplicate TOML prototypes") {
    engine::sim::PrototypeDb db;
    engine::sim::PrototypeRecord duplicate{};
    duplicate.category = "master";
    duplicate.id = "dup";
    duplicate.numbers["milestone_level"] = 1;
    duplicate.numbers["milestone_skill"] = 10;
    duplicate.numbers["milestone_level_0"] = 2;
    duplicate.numbers["milestone_skill_0"] = 20;
    db.upsert(duplicate);
    auto rejected = import_campaign_catalog(db);
    REQUIRE_FALSE(rejected.has_value());
    const auto duplicated_milestone = std::ranges::any_of(rejected.error(), [](const ValidationIssue& issue) {
        return StrView{issue.field} == "milestone_level" && StrView{issue.message}.contains("duplicate milestone");
    });
    CHECK(duplicated_milestone);

    const fixtures::TemporaryDirectory temporary;
    const auto directory = temporary.path() / "test.duplicate";
    using namespace fixtures::control;
    write_text(directory / "pack.toml", manifest("test.duplicate", "[dependencies]\n\"bof3.base\" = \"0.1.0\"\n"));
    write_text(directory / "data/rows.toml", "[[master]]\nid = \"dup\"\nname = \"First\"\n"
                                             "[[master]]\nid = \"dup\"\nname = \"Second\"\n");
    auto mounted = mount_package_from_path(directory);
    REQUIRE(mounted.has_value());

    engine::sim::SimWorld world;
    TwoStageModLoader loader(world);
    register_campaign_catalog_schemas(loader.prototypes());
    REQUIRE(loader.plan_mods({base_package(), std::move(mounted->package)}).has_value());
    auto stage1 = loader.run_stage1_data();
    REQUIRE_FALSE(stage1.has_value());
    REQUIRE_FALSE(stage1.error().validation_issues.empty());
    CHECK(stage1.error().validation_issues.front().message.contains("duplicate"));
}
