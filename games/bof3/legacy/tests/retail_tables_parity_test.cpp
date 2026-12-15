#include <bof3/content.hpp>
#include <bof3/legacy/retail_adapter.hpp>
#include <bof3/legacy/retail_tables.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <cstdlib>
#include <doctest/doctest.h>
#include <iostream>

namespace {

using namespace bof3::legacy;

TEST_CASE("retail_tables_parity_test: test_ps1_memory_card_synthetic_import") {
    Ps1MemoryCardImport expected{};
    expected.area_id = "cedar_woods";
    expected.zenny = 12345;
    expected.hero_level = 14u;
    expected.hero_hp = 240;
    expected.hero_pwr = 48;
    expected.inventory_items = {{101u, 12}, {205u, 3}};

    auto raw = encode_synthetic_ps1_mc_block(expected);
    const auto imported = import_ps1_memory_card_block(raw);
    REQUIRE_MESSAGE(imported.has_value(), "synthetic PS1 memory-card import failed");
    REQUIRE_MESSAGE((imported->area_id == expected.area_id && imported->zenny == expected.zenny &&
                     imported->hero_level == expected.hero_level && imported->hero_hp == expected.hero_hp &&
                     imported->hero_pwr == expected.hero_pwr && imported->inventory_items == expected.inventory_items),
                    "PS1 memory-card import round-trip mismatch");

    // Verify corrupted byte fails checksum validation
    raw[100] ^= byte{0xFFu};
    REQUIRE_MESSAGE(!import_ps1_memory_card_block(raw).has_value(), "corrupted PS1 memory-card block must be rejected");
}

void check_enemy_catalog(const engine::sim::PrototypeDb& db) {
    usize thefts = 0;
    usize drops = 0;
    usize scripted = 0;
    usize skill_count = 0;
    std::vector<u32> bosses;
    for (const auto& key : db.ids("enemy")) {
        const auto* row = db.find("enemy", key);
        REQUIRE(row);
        const auto& numbers = row->numbers;
        const u32 id = static_cast<u32>(numbers.at("index"));
        if (row->flags.at("boss")) {
            ++scripted;
            if (!std::ranges::contains(bosses, id)) bosses.push_back(id);
        }
        if (numbers.at("steal_rate") > 0) ++thefts;
        if (numbers.at("drop_rate") > 0) ++drops;
        for (const auto& [field, value] : numbers) {
            if (!field.starts_with("skill_")) continue;
            ++skill_count;
            CHECK(db.find("ability", "ability_" + std::to_string(static_cast<u32>(value))) != nullptr);
        }
        if (id == 181) {
            CHECK(row->strings.at("name") == "Myria");
            CHECK(numbers.at("special_id") == 62);
            CHECK(numbers.at("hp") == 20000);
            CHECK(numbers.at("ap") == 10000);
            CHECK(numbers.at("intellect") == 150);
            CHECK(numbers.at("resistance_8") == 7);
            CHECK(numbers.at("skill_0") == 58);
            CHECK(numbers.at("skill_9") == 106);
        }
        if (id == 23) {
            CHECK(row->strings.at("name") == "Eye Goo");
            CHECK(numbers.at("pattern") == 0);
            CHECK(numbers.at("action_flags") == 224);
            CHECK(numbers.at("reactions") == 2);
            CHECK(numbers.at("steal_item") == 3);
            CHECK(numbers.at("steal_rate") == 5);
            CHECK(numbers.at("drop_item") == 4);
            CHECK(numbers.at("drop_rate") == 3);
            CHECK(numbers.at("skill_0") == 152);
            CHECK_FALSE(numbers.contains("skill_1"));
        }
    }
    CHECK(scripted == 63);
    CHECK(bosses.size() == 61);
    CHECK(std::ranges::contains(bosses, 181u));
    CHECK_FALSE(std::ranges::contains(bosses, 12u)); // invulnerable Worker
    CHECK(thefts == 423);
    CHECK(drops == 352);
    CHECK(skill_count == 797);
}

TEST_CASE("The client ability table retains the original byte indices and combat flags") {
    const char* source = std::getenv("BOF3_DISC");
    Str error;
    std::vector<bof3::Ability> abilities(1);
    abilities[0].name = "old";
    CHECK_FALSE(engine_load_abilities(nullptr, &abilities, &error));
    CHECK(abilities.front().name == "old");
    if (!source || !*source) return;

    REQUIRE_MESSAGE(engine_load_abilities(source, &abilities, &error), error.c_str());
    REQUIRE(abilities.size() == 228);
    CHECK(abilities[0].name.empty());
    CHECK(abilities[70].name == "Heal");
    CHECK(abilities[70].description == "Heal light wounds on one target");
    CHECK(abilities[70].cost == 4);
    CHECK(abilities[70].power == 20);
    const auto& burn = abilities[118];
    CHECK(burn.name == "Burn");
    CHECK(burn.description == "Flame attack vs one target");
    CHECK(burn.id == 118);
    CHECK(burn.elements == 1);
    CHECK(burn.type == 0x13);
    CHECK(burn.ability_flags == 0x16);
    CHECK(abilities[216].name == "Steal");
    CHECK(abilities.back().name == "MeteorStrike");
}

TEST_CASE("Retail party, master, and dragon gene tables decode cleanly from disc") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || !*disc_env) return;
    engine::sim::PrototypeDb party;
    Str error;
    REQUIRE_MESSAGE(engine_load_party(disc_env, &party, &error), error.c_str());
    REQUIRE(party.count("character") == 7);
    REQUIRE(party.count("master") == 17);
    REQUIRE(party.count("dragon_gene") == 18);
    CHECK(party.count("dragon_splice") == 25);
    CHECK(party.count("growth") == 693);

    const auto* whelp = party.find("dragon_form", "whelp");
    REQUIRE(whelp);
    CHECK(whelp->numbers.at("index") == 10);
    CHECK(whelp->numbers.at("hp") == 15);
    CHECK(whelp->numbers.at("ap") == 15);
    CHECK(whelp->numbers.at("resistance_0") == 6);
    CHECK(whelp->numbers.at("skill_0") == 120);

    const auto* ryu = party.find("character", "ryu");
    REQUIRE(ryu);
    CHECK(ryu->numbers.at("hp") == 20);
    CHECK(ryu->numbers.at("ap") == 11);
    CHECK(ryu->numbers.at("weapon") == 1);
    CHECK(ryu->numbers.at("skill_0") == 70);

    const auto* nina = party.find("character", "nina");
    REQUIRE(nina);
    CHECK(nina->numbers.at("exp") == 90);
    CHECK(nina->numbers.at("skill_2") == 97);

    const auto* bunyan = party.find("master", "bunyan");
    REQUIRE(bunyan);
    CHECK(bunyan->numbers.at("intel_mod") == -3);
    CHECK(bunyan->numbers.at("milestone_level_3") == 10);
    CHECK(bunyan->numbers.at("milestone_skill_3") == 20);

    const auto* gene = party.find("dragon_gene", "question");
    REQUIRE(gene);
    CHECK(gene->strings.at("name") == "???");
    CHECK(gene->numbers.at("index") == 13);
    CHECK(gene->strings.at("description") == "When spliced...?");
    CHECK(gene->numbers.at("ap_cost") == 8);

    usize lessons = 0;
    for (const auto& id : party.ids("master")) {
        for (const auto& [key, skill] : party.find("master", id)->numbers) {
            if (!key.starts_with("milestone_skill")) continue;
            CHECK(skill > 0);
            CHECK(skill < 228);
            ++lessons;
        }
    }
    CHECK(lessons == 55);
}

void check_village_and_manillo(const engine::sim::PrototypeDb& db) {
    CHECK(db.count("fairy") == 60);
    CHECK(db.count("expedition") == 3);
    CHECK(db.count("numbers_prize") == 48);
    CHECK(db.count("village_gift") == 20);
    REQUIRE(db.find("fairy", "0"));
    CHECK(db.find("fairy", "0")->strings.at("name") == "Palce");
    CHECK(db.find("fairy", "0")->numbers.at("hunting") == 3);
    REQUIRE(db.find("shisu_text", "43"));
    CHECK(db.find("shisu_text", "43")->strings.at("text") == "Knead the shisu");
    CHECK(db.count("rod") == 6);
    CHECK(db.count("lure") == 18);
    CHECK(db.count("fish") == 22);
    CHECK(db.count("fishing_spot") == 17);
    CHECK(db.count("manillo") == 55);
    REQUIRE(db.find("fish", "76"));
    CHECK(db.find("fish", "76")->numbers.at("points") == 999);
}

TEST_CASE("retail_tables_parity_test: test_retail_tables_bulk_enumeration") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[games_bof3_retail_tables_parity] BOF3_DISC unset; skipping disc table enumeration.\n";
        return;
    }

    DiscCueReader disc;
    const auto opened = disc.open(disc_env);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    Str error;
    std::vector<bof3::Item> catalog;
    REQUIRE_MESSAGE(engine_load_items(disc_env, &catalog, &error), error.c_str());
    REQUIRE(catalog.size() == 306);
    CHECK(catalog.at(2).name == "Healing Herb");
    CHECK(catalog.at(2).price == 10);
    CHECK(catalog.at(91).name == "Dagger");
    CHECK(catalog.at(91).pwr == 4);
    CHECK(catalog.at(91).price == 50);
    CHECK(catalog.at(173).name == "Clothing");
    CHECK(catalog.at(173).def == 2);
    CHECK(catalog.at(173).agl == -3);
    CHECK(catalog.at(290).name == "Master's Rod");
    CHECK(catalog.back().name == "Fountain Pen");
    CHECK(catalog[2].description == "Restores 40HP");
    CHECK(catalog[2].effect == 2);
    CHECK(catalog[55].magnitude == 20);
    CHECK(catalog[75].magnitude == 180);
    CHECK(catalog[91].slot == 1);
    CHECK(catalog[91].eligible == 25);
    CHECK(catalog[290].description.starts_with("Ultimate rod"));
    CHECK(std::ranges::count(catalog, 10, &bof3::Item::slot) == 18);
    CHECK(std::ranges::count(catalog, 11, &bof3::Item::slot) == 6);

    std::vector<bof3::Shop> stores;
    REQUIRE_MESSAGE(engine_load_stores(disc_env, &stores, &error), error.c_str());
    REQUIRE(stores.size() == 40);
    usize total = 0;
    for (const auto& store : stores) {
        total += store.slots.size();
        for (const auto& [category, id] : store.slots) {
            REQUIRE(std::ranges::any_of(catalog,
                                        [&](const auto& item) { return item.id == id && item.category == category; }));
        }
    }
    CHECK(total == 358);
    REQUIRE(stores[1].slots.size() == 11);
    CHECK(stores[1].slots.front().first == 0);
    CHECK(stores[1].slots.front().second == 3);
    CHECK_FALSE(engine_load_stores(nullptr, &stores, &error));
    CHECK(stores.size() == 40);

    engine::sim::PrototypeDb db;
    const auto counts = lower_retail_tables_to_prototypes(disc, db);
    REQUIRE_MESSAGE(counts.has_value(), (counts ? "" : counts.error().c_str()));

    std::cout << "[games_bof3_retail_tables_parity] lowered retail tables from BOF3_DISC:"
              << " abilities=" << counts->abilities << "/228"
              << " items=" << counts->items << " equipment=" << counts->equipment << " enemies=" << counts->enemies
              << " encounters=" << counts->encounters << " shops=" << counts->shops << " masters=" << counts->masters
              << "/17"
              << " dragon_genes=" << counts->dragon_genes << "/18"
              << " fishing=" << counts->fishing_catalog << " emi_scanned=" << counts->emi_archives_scanned
              << " total_prototypes=" << db.total_count() << '\n';

    check_village_and_manillo(db);
    check_enemy_catalog(db);
    REQUIRE_MESSAGE(counts->abilities == 228u, "expected 228 retail abilities from GAME.EMI");
    REQUIRE_MESSAGE((counts->encounters > 0u && counts->enemies == 448u),
                    "expected real retail encounters and enemies from disc");
    REQUIRE_MESSAGE((counts->masters == 17u && counts->dragon_genes == 18u), "expected 17 masters and 18 dragon genes");
    REQUIRE_MESSAGE(
        (counts->items == 106u && counts->equipment == 200u && counts->shops == 40u && counts->fishing_catalog == 24u),
        "retail catalog prototype counts mismatch");
    REQUIRE_MESSAGE((db.count("ability") == 228u && db.count("dragon_gene") == 18u && db.count("master") == 17u),
                    "PrototypeDb category counts mismatch");
}

} // namespace
