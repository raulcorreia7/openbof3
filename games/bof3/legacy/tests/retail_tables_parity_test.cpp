#include <bof3/legacy/retail_tables.hpp>
#include <engine/sim/host_bridge.hpp>

#include "../../src/activities.hpp"
#include "../../src/mod_menu.hpp"
#include "../../src/party_catalog.hpp"
#include "../../src/save_diary.hpp"
#include "../../src/session.hpp"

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

TEST_CASE("Retail opening party survives a SaveDiary round trip and hands off to the regular party") {
    using namespace bof3;
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || !*disc_env) return;
    Session game;
    ModMenu mods(game.world);
    auto& party = mods.host().prototypes();
    Str error;
    REQUIRE_MESSAGE(engine_load_party(disc_env, &party, &error), error.c_str());
    REQUIRE(party.count("character") == 7);
    REQUIRE(party.count("master") == 17);
    REQUIRE(party.count("dragon_gene") == 18);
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
    CHECK(party.count("dragon_splice") == 25);
    const auto trygon = fuse_dragon_genes(game.world, &party, std::to_array<StrView>({"frost", "thunder", "flame"}));
    CHECK(trygon.form_id == "trygon");
    CHECK(trygon.hp_mult == doctest::Approx(2.2));
    CHECK(trygon.granted_abilities == std::vector<u64>{122, 123, 124, 121, 13, 217});
    const auto kaiser =
        fuse_dragon_genes(game.world, &party, std::to_array<StrView>({"trance", "radiance", "infinity"}));
    CHECK(kaiser.form_id == "kaiser_controlled");
    CHECK(kaiser.granted_abilities == std::vector<u64>{131, 21, 54, 217});
    const auto hybrid = fuse_dragon_genes(game.world, &party, std::to_array<StrView>({"fusion"}), "Nina", "Garr");
    CHECK(hybrid.form_id == "hybrid");
    REQUIRE(hybrid.splice_id == "hybrid_0");
    CHECK(party.find("dragon_splice", hybrid.splice_id)->numbers.at("resistance_4") == 6);
    CHECK(hybrid.intel_mult == doctest::Approx(2.5));
    CHECK(std::ranges::contains(hybrid.granted_abilities, 225u));
    const auto magic = fuse_dragon_genes(game.world, &party, std::to_array<StrView>({"thorn", "eldritch", "flame"}));
    CHECK(magic.pwr_mult == doctest::Approx(1.0));
    CHECK(magic.intel_mult == doctest::Approx(1.6));
    CHECK(magic.granted_abilities == std::vector<u64>{121, 13, 122, 133, 93, 115, 72, 73, 217});
    const auto combo = fuse_dragon_genes(game.world, &party, std::to_array<StrView>({"shadow", "eldritch", "flame"}));
    CHECK(combo.granted_abilities == std::vector<u64>{121, 13, 122, 133, 93, 55, 126, 9, 106, 217});
    const auto shifted =
        fuse_dragon_genes(game.world, &party, std::to_array<StrView>({"fusion", "question"}), "Momo", "Peco");
    CHECK(shifted.splice_id == "hybrid_9");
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

    game.prototypes = &party;
    game.area = {"area002", 50, 50, {3.0f, 0.0f, 7.0f}};
    REQUIRE(start_whelp(game));
    game.world.registry().get<MemberName>(game.roster.active.front()).alias = "Sky";
    const auto saved = write_diary(game);
    REQUIRE(read_diary(game, saved));
    REQUIRE(is_whelp(game));
    const auto& registry = game.world.registry();
    const auto actor = game.roster.active.front();
    CHECK(registry.get<ActorStats>(actor).hp == 15);
    CHECK(has_ability(registry.get<AbilityBook>(actor), 120));
    SUBCASE("Leaving the cage restores only the named child without free genes") {
        REQUIRE(start_child(game));
        REQUIRE(game.roster.active.size() == 1);
        CHECK(game.roster.reserve.empty());
        const auto child = game.roster.active.front();
        CHECK(registry.get<MemberName>(child).name == "Ryu");
        CHECK(registry.get<MemberName>(child).alias == "Sky");
        CHECK(registry.get<ActorStats>(child).hp == 20);
        CHECK(has_ability(registry.get<AbilityBook>(child), 70));
        CHECK(game.genes.unlocked_genes.empty());
        CHECK_FALSE(start_child(game));
    }
    SUBCASE("Developer travel restores the wider party") {
        start_party(game, mods, false);
        CHECK_FALSE(registry.valid(actor));
        REQUIRE(game.roster.active.size() == 3);
        CHECK(registry.get<MemberName>(game.roster.active.front()).name == "Ryu");
        CHECK(registry.get<MemberName>(game.roster.active.front()).display() == "Sky");
        CHECK(game.masters.masters.at("bunyan").milestone_skills.size() == 4);
        CHECK(game.genes.has("flame"));
        CHECK_FALSE(game.genes.has("infinity"));
        CHECK_FALSE(all_skills(game));
        CHECK(party.count("growth") == 693);
        const auto hero = game.roster.active.front();
        CHECK(character_xp_for_level(game.world, hero, 4, party) == 60);
        CHECK(character_xp_for_level(game.world, game.roster.active[1], 5, party) == 84);
        CHECK(grant_experience(game.world, hero, 9, {}, game.masters, &party) == 0);
        REQUIRE(grant_experience(game.world, hero, 1, {}, game.masters, &party) == 1);
        const auto& stats = registry.get<ActorStats>(hero);
        CHECK(stats.max_hp == 22);
        CHECK(stats.hp == 20);
        CHECK(stats.max_ap == 11);
        CHECK(stats.ap == 11);
        CHECK(stats.pwr == 13);
        CHECK(stats.def == 10);
        CHECK(stats.agl == 9);
        CHECK(stats.intel == 11);
        apprentice_to_master(game.world, hero, game.world.registry().create(), "bunyan");
        CHECK(grant_experience(game.world, hero, 50, {}, game.masters, &party) == 2);
        CHECK(stats.max_hp == 33);
        CHECK(stats.hp == 20);
        CHECK(stats.pwr == 19);
        CHECK(has_ability(registry.get<AbilityBook>(hero), 75));
        CHECK(has_ability(registry.get<AbilityBook>(hero), 170));
    }
}

TEST_CASE("Developer party grants all named abilities without overwriting learned skills") {
    using namespace bof3;
    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;
    Session game;
    ModMenu mods(game.world);
    auto& party = mods.host().prototypes();
    Str error;
    REQUIRE_MESSAGE(engine_load_party(source, &party, &error), error.c_str());
    std::vector<Ability> abilities;
    REQUIRE_MESSAGE(engine_load_abilities(source, &abilities, &error), error.c_str());
    game.abilities = abilities;
    game.area = {"dev_gym", 50, 50, {3.0f, 0.0f, 7.0f}};
    start_party(game, mods, true);
    REQUIRE(game.roster.active.size() == 7);
    REQUIRE(game.masters.masters.size() == 17);
    REQUIRE(game.genes.unlocked_genes.size() == 18);
    REQUIRE(all_skills(game));
    auto actor = game.roster.active.front();
    const auto book = available_abilities(game, actor);
    for (const auto& ability : abilities) {
        if (!ability.name.empty()) CHECK(std::ranges::contains(book, ability.id));
    }
    learn_ability(game.world.registry().get<AbilityBook>(actor), 216);
    const auto save = write_diary(game);
    REQUIRE(read_diary(game, save));
    CHECK(all_skills(game));
    actor = game.roster.active.front();
    set_all_skills(game, false);
    CHECK(available_abilities(game, actor) == std::vector<u64>{70, 216});
    const auto target = character_xp_for_level(game.world, actor, 500, party);
    CHECK(grant_experience(game.world, actor, target, {}, game.masters, &party) == 499);
    CHECK(game.world.registry().get<ActorStats>(actor).level == 500);
}

void check_village(const engine::sim::PrototypeDb& db, const std::vector<bof3::Item>& catalog) {
    using namespace bof3;
    using namespace engine::sim;
    CHECK(db.count("fairy") == 60);
    CHECK(db.count("expedition") == 3);
    CHECK(db.count("numbers_prize") == 48);
    CHECK(db.count("village_gift") == 20);
    REQUIRE(db.find("fairy", "0"));
    CHECK(db.find("fairy", "0")->strings.at("name") == "Palce");
    CHECK(db.find("fairy", "0")->numbers.at("hunting") == 3);
    REQUIRE(db.find("shisu_text", "43"));
    CHECK(db.find("shisu_text", "43")->strings.at("text") == "Knead the shisu");
    Session game;
    game.prototypes = &db;
    game.catalog = catalog;
    for (const auto& item : catalog)
        game.items.add({item_id(item.category, item.id), item.name, static_cast<ItemCategory>(item.category)});
    Activities panel;
    auto press = [&](u32 key) { REQUIRE_FALSE(panel.update(game, key, 0.01f)); };
    panel.open(game, Activity::FairyVillage);
    for (u32 i = 0; i < 6; ++i) press(HostInputDown);
    press(HostInputConfirm);
    press(HostInputConfirm);
    panel.open(game, Activity::FairyVillage);
    press(HostInputConfirm);
    CHECK(game.inventory.items.size() == 1);
    for (u32 i = 0; i < 3; ++i) press(HostInputConfirm);
    panel.open(game, Activity::FairyVillage);
    for (u32 i = 0; i < 4; ++i) press(HostInputDown);
    RenderFrameOutput frame;
    panel.draw(game, frame);
    CHECK(std::ranges::count(frame.labels, "Jill", &RenderLabel::text) == 1);
}

void check_manillo(const engine::sim::PrototypeDb& db, const std::vector<bof3::Item>& catalog) {
    using namespace bof3;
    using namespace engine::sim;
    CHECK(db.count("rod") == 6);
    CHECK(db.count("lure") == 18);
    CHECK(db.count("fish") == 22);
    CHECK(db.count("fishing_spot") == 17);
    CHECK(db.count("manillo") == 55);
    REQUIRE(db.find("fish", "76"));
    CHECK(db.find("fish", "76")->numbers.at("points") == 999);
    Session game;
    game.prototypes = &db;
    game.catalog = catalog;
    for (const auto& item : catalog)
        game.items.add({item_id(item.category, item.id), item.name, static_cast<ItemCategory>(item.category)});
    auto& inventory = game.inventory.items;
    inventory[item_id(3, 44)] = 1; // Coin
    inventory[item_id(3, 46)] = 1; // Wooden Rod
    inventory[item_id(0, 60)] = 2; // Rainbow Trout
    inventory[item_id(0, 59)] = 1; // Trout
    Activities panel;
    panel.open(game, Activity::Fishing);
    auto press = [&](u32 key, f32 dt = .01f) { REQUIRE_FALSE(panel.update(game, key, dt)); };
    press(HostInputUp);
    press(HostInputConfirm);
    press(HostInputRight);
    press(HostInputConfirm);
    press(HostInputDown);
    press(HostInputConfirm);
    for (usize i = 0; i < 8; ++i) {
        press(HostInputConfirm, .25f);
        press(HostInputNone, .05f);
        press(HostInputNone, .20f);
        RenderFrameOutput frame;
        panel.draw(game, frame);
        if (frame.status_banner.starts_with("Manillo")) break;
    }
    press(HostInputDown);
    press(HostInputConfirm);
    CHECK_FALSE(inventory.contains(item_id(1, 5)));
    CHECK(inventory.at(item_id(0, 60)) == 2);
    ++inventory.at(item_id(0, 59));
    press(HostInputConfirm);
    CHECK(inventory.at(item_id(1, 5)) == 1);
    CHECK_FALSE(inventory.contains(item_id(0, 60)));
    CHECK_FALSE(inventory.contains(item_id(0, 59)));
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

    check_manillo(db, catalog);
    check_village(db, catalog);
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
