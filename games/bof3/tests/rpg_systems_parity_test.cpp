#include <bof3/compat/activities.hpp>
#include <bof3/compat/progression.hpp>
#include <bof3/rpg_systems.hpp>
#include <engine/sim/luau_host.hpp>

#include "../src/activities.hpp"
#include "../src/session.hpp"

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {

using namespace bof3;
using namespace engine::core;
using namespace engine::sim;

Str read_file_str(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("failed to read file: " + path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

TEST_CASE("Char_ApplyLevelUps crosses the Purify threshold without refreshing current HP or AP") {
    SimWorld world;
    register_rpg_pipelines(world);
    PrototypeDb db;
    db.upsert({"character", "ryu", {{"growth_levels", 99}}, {{"name", "Ryu"}}, {}});
    db.upsert({"growth",
               "ryu_4",
               {{"exp", 60}, {"hp", 4}, {"ap", 3}, {"pwr", 1}, {"def", 1}, {"agl", 0}, {"intel", 3}, {"skill_0", 75}},
               {},
               {}});
    auto& registry = world.registry();
    const auto actor = registry.create();
    registry.emplace<MemberName>(actor, "Ryu");
    auto& stats = registry.emplace<ActorStats>(actor, ActorStats{9, 25, 2, 8, 10, 12, 11, 18, 3, {}});
    registry.emplace<CharacterProgression>(actor).exp = 58;
    auto& book = registry.emplace<AbilityBook>(actor);
    learn_ability(book, 70);
    CHECK(grant_experience(world, actor, 1, {}, {}, &db) == 0);
    CHECK_FALSE(has_ability(book, 75));
    REQUIRE(grant_experience(world, actor, 1, {}, {}, &db) == 1);
    CHECK(stats.level == 4);
    CHECK(stats.max_hp == 29);
    CHECK(stats.max_ap == 11);
    CHECK(stats.hp == 9);
    CHECK(stats.ap == 2);
    CHECK(stats.pwr == 11);
    CHECK(stats.def == 13);
    CHECK(stats.agl == 11);
    CHECK(stats.intel == 21);
    CHECK(book.learned_ids == std::vector<u64>{70, 75});
}

TEST_CASE("Battle_RebuildFormAffinities resolves form, stats, ranks and ordered combos") {
    SimWorld world;
    register_rpg_pipelines(world);
    PrototypeDb db;
    db.upsert({"dragon_splice", "whelp", {{"hp_mult", 1.2}, {"skill_0", 120}, {"skill_1", 8}}, {}, {}});
    db.upsert({"dragon_splice",
               "dragon",
               {{"hp_mult", 1.8}, {"pwr_mult", 1.5}, {"intel_mult", 1.0}, {"skill_0", 121}, {"skill_1", 13}},
               {},
               {}});
    db.upsert({"dragon_gene", "flame", {{"index", 0}, {"skill_0", 122}, {"skill_1", 133}}, {}, {{"base", true}}});
    db.upsert({"dragon_gene", "frost", {{"index", 1}, {"skill_0", 123}, {"skill_1", 134}}, {}, {{"base", true}}});
    db.upsert({"dragon_gene", "eldritch", {{"index", 7}}, {}, {{"base", true}}});
    db.upsert({"dragon_gene", "thorn", {{"index", 10}}, {}, {{"base", true}}});
    db.upsert({"dragon_gene", "reverse", {{"index", 11}}, {}, {{"base", true}}});
    const auto reversed = fuse_dragon_genes(world, &db, std::to_array<StrView>({"reverse", "flame"}));
    CHECK(reversed.form_id == "frost_whelp");
    CHECK(reversed.granted_abilities == std::vector<u64>{120, 8, 123, 134, 217});
    REQUIRE(reversed.affinity_ranks);
    CHECK(reversed.affinity_ranks->at(0) == 1);
    CHECK(reversed.affinity_ranks->at(1) == 6);
    const auto neutral = fuse_dragon_genes(world, &db, std::to_array<StrView>({"flame", "frost"}));
    CHECK(neutral.form_id == "dragon");
    CHECK(neutral.granted_abilities == std::vector<u64>{121, 13, 217});
    const auto magic = fuse_dragon_genes(world, &db, std::to_array<StrView>({"thorn", "eldritch", "flame"}));
    CHECK(magic.pwr_mult == doctest::Approx(1.0));
    CHECK(magic.intel_mult == doctest::Approx(1.6));
    CHECK(magic.granted_abilities == std::vector<u64>{121, 13, 122, 133, 93, 115, 72, 73, 217});
    REQUIRE(magic.affinity_ranks);
    CHECK(magic.affinity_ranks->at(0) == 7);
    CHECK(magic.affinity_ranks->at(1) == 0);
}

TEST_CASE("Battle_PickFormation requires two living allies and the specific hybrid modifier") {
    SimWorld world;
    register_rpg_pipelines(world);
    PrototypeDb db;
    for (usize i = 0; i < 10; ++i) db.upsert({"dragon_splice", "hybrid_" + std::to_string(i), {}, {}, {}});
    db.upsert({"dragon_splice", "whelp", {}, {}, {}});
    db.upsert({"dragon_splice", "warrior", {}, {}, {}});
    db.upsert({"dragon_gene", "force", {{"index", 5}}, {}, {{"base", true}}});
    db.upsert({"dragon_gene", "shadow", {{"index", 3}}, {}, {{"base", true}}});
    db.upsert({"dragon_splice", "myrmidon", {{"index", 12}}, {{"gene_0", "force"}, {"gene_1", "trance"}}, {}});
    const auto form = [&](StrView first, StrView second, StrView modifier) {
        return fuse_dragon_genes(world, &db, std::to_array<StrView>({"fusion", modifier}), first, second).splice_id;
    };
    CHECK(form("Nina", "", "eldritch") == "whelp");
    CHECK(form("Garr", "Nina", "flame") == "hybrid_0");
    CHECK(form("Nina", "Peco", "eldritch") == "hybrid_1");
    CHECK(form("Garr", "Peco", "shadow") == "hybrid_3");
    CHECK(form("Peco", "Rei", "force") == "hybrid_2");
    CHECK(form("Rei", "Garr", "force") == "warrior");
    const auto mixed = std::to_array<StrView>({"force", "trance", "fusion"});
    CHECK(fuse_dragon_genes(world, &db, mixed, "Rei", "Garr").splice_id == "myrmidon");
    CHECK(fuse_dragon_genes(world, &db, mixed, "Nina", "Rei").splice_id == "hybrid_7");
    CHECK(form("Momo", "Garr", "shadow") == "whelp");
    CHECK(form("Momo", "Rei", "force") == "hybrid_7");
    CHECK(form("Rei", "Nina", "question") == "hybrid_6");
    CHECK(form("Momo", "Nina", "question") == "hybrid_9");
    CHECK(form("Peco", "Momo", "shadow") == "hybrid_8");
}

TEST_CASE("rpg_systems_parity_test: test_vanilla_caps_rpg_parity") {
    SimWorld world;
    register_rpg_pipelines(world);

    LuauHost luau(world);
    ModScriptSet caps{"bof3.vanilla_caps", {}, {}, {}, read_file_str(BOF3_VANILLA_CAPS_LUAU)};
    const std::array<ModScriptSet, 1> mods{caps};
    REQUIRE_MESSAGE(luau.run_stage2_control(mods).has_value(), "vanilla_caps control.luau failed");

    // 1. RW-25: PartyRoster (4 members -> 3 active + 1 reserve under vanilla_caps, swap, reorder, formations)
    PartyRoster roster;
    std::array<entt::entity, 4> heroes{};
    for (entt::entity& hero : heroes) {
        hero = world.registry().create();
        world.registry().emplace<ActorStats>(hero, ActorStats{120, 120, 30, 30, 20, 15, 14, 12, 1, {}});
        world.registry().emplace<AbilityBook>(hero);
        party_add_member(world, roster, hero, true);
    }
    REQUIRE_MESSAGE((roster.active.size() == 3u && roster.reserve.size() == 1u),
                    "vanilla_caps must clamp active party to 3");
    REQUIRE_MESSAGE(party_swap_members(roster, 2u, 0u), "party_swap_members failed");
    REQUIRE_MESSAGE((roster.active[2] == heroes[3] && roster.reserve[0] == heroes[2]), "swap order mismatch");
    REQUIRE_MESSAGE(party_reorder_active(roster, 0u, 1u), "party_reorder_active failed");
    REQUIRE_MESSAGE((roster.active[0] == heroes[1] && roster.active[1] == heroes[0]), "reorder mismatch");

    const FormationBonus atk_lead = compute_formation_bonus(world, FormationKind::Attack, 0u);
    const FormationBonus def_bonus = compute_formation_bonus(world, FormationKind::Defense, 0u);
    const FormationBonus mag_bonus = compute_formation_bonus(world, FormationKind::Magic, 0u);
    REQUIRE_MESSAGE((atk_lead.pwr_mult > 1.2 && def_bonus.def_mult > 1.25 && mag_bonus.intel_mult > 1.25),
                    "formation bonus multipliers mismatch");

    // 2. RW-26 & RW-29: Masters Apprenticeship ("ApprenticeOf") + XP curve + Level-Up + milestone skills
    MasterCatalog masters;
    masters.register_defaults();
    const entt::entity bunyan_ent = world.registry().create();
    apprentice_to_master(world, heroes[0], bunyan_ent, "bunyan");
    REQUIRE_MESSAGE(world.relations().get_exclusive(heroes[0], kRelApprenticeOf) == bunyan_ent,
                    "RelationStore ApprenticeOf link missing");

    const GrowthProfile growth{};
    const i64 xp_to_lv6 = xp_required_for_level(6u, growth.base_xp_step);
    const u32 lv_gained = grant_experience(world, heroes[0], xp_to_lv6, growth, masters);
    REQUIRE_MESSAGE(lv_gained == 5u, "expected 5 levels gained under Bunyan");
    const auto& st0 = world.registry().get<ActorStats>(heroes[0]);
    REQUIRE_MESSAGE(st0.level == 6u, "expected hero level 6");
    // Bunyan adds +2 PWR per level on top of +5 base = +7/lv -> 20 + 35 = 55
    REQUIRE_MESSAGE(st0.pwr == 55, "Bunyan PWR growth modifier mismatch");
    const auto& book0 = world.registry().get<AbilityBook>(heroes[0]);
    REQUIRE_MESSAGE((has_ability(book0, 2001u) && has_ability(book0, 2002u)), "Bunyan milestone skills not awarded");

    // 3. RW-27: Dynamic RelationStore Equipment ("EquippedIn") + stat preview + eligibility
    ItemCatalog catalog;
    catalog.add(ItemDef{501u, "broad_sword", ItemCategory::Weapon, 200, 0, 18, 0, 0, 0, 1u});
    catalog.add(ItemDef{502u, "dragon_blade", ItemCategory::Weapon, 800, 0, 45, 5, 0, 0, 1u});
    catalog.add(ItemDef{503u, "mage_staff", ItemCategory::Weapon, 300, 0, 4, 0, 0, 25, 2u});

    Inventory inv;
    inv.zenny = 2000;
    inv.items[501u] = 1;
    inv.items[502u] = 1;
    inv.items[503u] = 1;
    inv.items[900u] = 2; // Skill Ink

    REQUIRE_MESSAGE(!equip_item(world, heroes[0], "weapon"_id, 503u, inv, catalog, 1u),
                    "ineligible actor should not equip");
    REQUIRE_MESSAGE(equip_item(world, heroes[0], "weapon"_id, 501u, inv, catalog, 1u), "equip broad_sword failed");
    REQUIRE_MESSAGE(world.relations().get_exclusive(heroes[0], kRelEquippedIn, "weapon"_id) != entt::null,
                    "EquippedIn relation missing");

    const EquipStatDiff diff = preview_equip_stats(world, heroes[0], "weapon"_id, 502u, catalog);
    REQUIRE_MESSAGE((diff.delta_pwr == 27 && diff.delta_def == 5), "preview_equip_stats delta mismatch");
    const ActorStats eff = compute_effective_stats(world, heroes[0], catalog, FormationKind::Default, 0u);
    REQUIRE_MESSAGE(eff.pwr == 55 + 18, "effective stats after equip mismatch");
    REQUIRE_MESSAGE(unequip_item(world, heroes[0], "weapon"_id, inv), "unequip failed");
    REQUIRE_MESSAGE(inv.items[501u] == 1, "unequipped item not returned to inventory");

    // 4. RW-28 & RW-30: Abilities & Skill Notes (Skill Ink + Inoculation)
    const AbilityDef flare{2001u, "SuperCombo", 6, ElementKind::None, {}, AbilityUsability::BattleOnly, 40};
    REQUIRE_MESSAGE(can_use_ability(world, st0, book0, flare, true), "hero should use learned battle ability");
    REQUIRE_MESSAGE(!can_use_ability(world, st0, book0, flare, false), "battle-only ability must fail in field");

    SkillInkBank notes;
    REQUIRE_MESSAGE(record_skill_with_ink(book0, notes, inv, 2001u, 900u), "record_skill_with_ink failed");
    REQUIRE_MESSAGE(inv.items[900u] == 1, "skill ink not consumed");
    auto& book1 = world.registry().get<AbilityBook>(heroes[1]);
    REQUIRE_MESSAGE(inoculate_skill(book1, notes, 2001u), "inoculate_skill failed");
    REQUIRE_MESSAGE(count_party_ability(world, roster, 2001u) == 2u, "party ability count mismatch");
    REQUIRE_MESSAGE((forget_ability(book1, 2001u) && !has_ability(book1, 2001u)), "forget_ability failed");

    // 5. RW-31: Dragon Genes 1/2/3-gene fusion matrix
    DragonGeneBank genes;
    genes.unlock("flame");
    genes.unlock("force");
    genes.unlock("gross");
    genes.unlock("infinity");
    genes.unlock("trance");
    genes.unlock("radiance");
    const std::array<StrView, 1> g_flame{"flame"};
    const std::array<StrView, 2> g_behemoth{"force", "gross"};
    const std::array<StrView, 3> g_kaiser{"infinity", "trance", "radiance"};
    REQUIRE_MESSAGE(fuse_dragon_genes(world, nullptr, g_flame).form_id == "flame_whelp", "1-gene fusion mismatch");
    REQUIRE_MESSAGE(fuse_dragon_genes(world, nullptr, g_behemoth).form_id == "behemoth", "2-gene fusion mismatch");
    REQUIRE_MESSAGE(fuse_dragon_genes(world, nullptr, g_kaiser).form_id == "kaiser_controlled",
                    "3-gene Kaiser fusion mismatch");

    // 6. RW-33: Sell-Only Shop & Inn Rest
    ShopStock sell_only_shop{"fence.shop"_id, {{501u, 200, 5}}};
    REQUIRE_MESSAGE(!shop_buy_item_checked(world, inv, sell_only_shop, ShopMode::SellOnly, 501u, 1),
                    "sell-only shop must reject buy");
    world.registry().get<ActorStats>(heroes[0]).hp = 10;
    world.registry().get_or_emplace<CharacterProgression>(heroes[0]).poisoned = true;
    REQUIRE_MESSAGE(inn_rest(world, roster, inv, 50), "inn_rest failed");
    REQUIRE_MESSAGE(world.registry().get<ActorStats>(heroes[0]).hp ==
                        world.registry().get<ActorStats>(heroes[0]).max_hp,
                    "inn_rest did not restore HP");
    REQUIRE_MESSAGE(!world.registry().get<CharacterProgression>(heroes[0]).poisoned, "inn_rest did not clear status");

    // 7. RW-35: Versioned Semantic Save/Load + checksum tampering rejection + v1->v2 migration
    FieldArea area{"mcneil_village", 40, 40, Vec3{5.0f, 1.0f, 7.0f}};
    SaveDiary save = capture_save_diary(world, area, roster, inv, notes, genes);

    SaveDiary tampered = save;
    tampered.slice.zenny += 999;
    SimWorld bad_world;
    FieldArea bad_area{};
    PartyRoster bad_roster{};
    Inventory bad_inv{};
    SkillInkBank bad_notes{};
    DragonGeneBank bad_genes{};
    REQUIRE_MESSAGE(!restore_save_diary(bad_world, tampered, bad_area, bad_roster, bad_inv, bad_notes, bad_genes),
                    "tampered save checksum must be rejected");

    // Test forward-compatible v1 -> v2 migration
    SaveDiary v1_save = save;
    v1_save.schema_version = 1u;
    SimWorld restored_world;
    FieldArea restored_area{};
    PartyRoster restored_roster{};
    Inventory restored_inv{};
    SkillInkBank restored_notes{};
    DragonGeneBank restored_genes{};
    REQUIRE_MESSAGE(restore_save_diary(restored_world, v1_save, restored_area, restored_roster, restored_inv,
                                       restored_notes, restored_genes),
                    "v1->v2 semantic save restore failed");
    REQUIRE_MESSAGE((restored_area.area_id == "mcneil_village" && restored_roster.active.size() == 3u &&
                     restored_notes.stored_skills.contains(2001u) && restored_genes.has("infinity")),
                    "restored semantic save state mismatch");
}

TEST_CASE("rpg_systems_parity_test: test_uncapped_property_and_luau_custom_extensions") {
    SimWorld world;
    register_rpg_pipelines(world);

    // 1. Luau mod registers custom Master + custom 19th Dragon Gene in Stage 1
    LuauHost luau(world);
    const Str mod_data = R"luau(
data.extend({
    {
        type = "master",
        id = "custom_chrono_master",
        hp_mod = 50,
        pwr_mod = 25,
        def_mod = 15,
        agl_mod = 10,
        intel_mod = 20,
        milestone_level = 3,
        milestone_skill = 9001,
    },
    {
        type = "dragon_gene",
        id = "astral_void",
        hp_mult = 3.5,
        pwr_mult = 4.0,
        def_mult = 2.5,
        agl_mult = 2.2,
    },
})
)luau";
    const std::array<ModScriptSet, 1> mods{ModScriptSet{"mod.chrono_expansion", mod_data, {}, {}, {}}};
    REQUIRE_MESSAGE(luau.run_stage1_data(mods).has_value(), "Luau custom master/gene Stage 1 failed");

    MasterCatalog masters;
    masters.register_defaults();
    masters.sync_from_prototypes(luau.prototypes());
    REQUIRE_MESSAGE(masters.find("custom_chrono_master") != nullptr, "Luau custom master not imported");

    // 2. Uncapped party: 8 active members (>3)
    PartyRoster roster;
    for (u32 i = 0; i < 8u; ++i) {
        const entt::entity e = world.registry().create();
        world.registry().emplace<ActorStats>(e, ActorStats{100000, 100000, 2000, 2000, 15000, 8000, 4000, 5000, 1, {}});
        world.registry().emplace<AbilityBook>(e);
        party_add_member(world, roster, e, true);
    }
    REQUIRE_MESSAGE((roster.active.size() == 8u && roster.reserve.empty()),
                    "uncapped party must allow 8 active members");

    // 3. Uncapped Lv 500 (>99), 100k+ HP, 15k+ PWR under custom Luau Master
    const entt::entity lead = roster.active[0];
    const entt::entity chrono_ent = world.registry().create();
    apprentice_to_master(world, lead, chrono_ent, "custom_chrono_master");
    const GrowthProfile growth{};
    const i64 xp_lv500 = xp_required_for_level(500u, growth.base_xp_step);
    const u32 gained = grant_experience(world, lead, xp_lv500, growth, masters);
    REQUIRE_MESSAGE(gained == 499u, "expected 499 levels gained to Lv 500");
    const auto& lead_st = world.registry().get<ActorStats>(lead);
    REQUIRE_MESSAGE((lead_st.level == 500u && lead_st.max_hp > 100000 && lead_st.pwr > 15000),
                    "uncapped Lv 500 / 100k HP / 15k PWR property failed");
    REQUIRE_MESSAGE(has_ability(world.registry().get<AbilityBook>(lead), 9001u),
                    "Luau custom master milestone skill missing");

    // 4. Uncapped 16 equipment slots (>6) & 10,000 item stack (>99)
    ItemCatalog catalog;
    Inventory inv;
    inv.zenny = 250000000;
    inv.items[7000u] = 10000;
    for (u32 s = 0; s < 16u; ++s) {
        const u64 pid = 8000u + s;
        catalog.add(ItemDef{pid, "relic_" + std::to_string(s), ItemCategory::Accessory, 1000, 100, 50, 25, 10, 10});
        inv.items[pid] = 1;
        REQUIRE_MESSAGE(equip_item(world, lead, StrId{"relic_slot_" + std::to_string(s)}, pid, inv, catalog),
                        "uncapped 16-slot equip failed");
    }
    REQUIRE_MESSAGE(world.registry().get<ActorStats>(lead).equipment.size() == 16u, "expected 16 equipped slots");
    REQUIRE_MESSAGE(inv.items[7000u] == 10000, "expected 10,000 item stack uncapped");

    // 5. Custom 19th Dragon Gene fusion via Luau PrototypeDb
    const std::array<StrView, 1> custom_genes{"astral_void"};
    const DragonFormResult custom_form = fuse_dragon_genes(world, &luau.prototypes(), custom_genes);
    REQUIRE_MESSAGE(
        (custom_form.custom_mod_form && custom_form.form_id == "custom_astral_void" && custom_form.pwr_mult == 4.0),
        "Luau custom 19th dragon gene fusion failed");
}

TEST_CASE("Activity controls commit drafts explicitly and run transactions against the active session") {
    Session game;
    register_rpg_pipelines(game.world);
    auto& registry = game.world.registry();
    const auto actor = registry.create();
    auto& stats = registry.emplace<ActorStats>(actor);
    game.roster.active.push_back(actor);
    game.inventory.zenny = 100;
    Activities panel;
    auto press = [&](u32 key) { REQUIRE_FALSE(panel.update(game, key, 1.0f / 60.0f)); };
    auto render = [&] {
        RenderFrameOutput frame;
        panel.draw(game, frame);
        REQUIRE_FALSE(frame.labels.empty());
        return frame;
    };

    SUBCASE("Cancel restores a draft and locks the cursor during edit") {
        panel.open(game, Activity::Party);
        press(HostInputRight);
        CHECK(game.roster.formation == FormationKind::Default);
        press(HostInputConfirm);
        press(HostInputRight);
        press(HostInputDown);
        CHECK(render().menu_editing);
        CHECK(game.roster.formation == FormationKind::Default);
        press(HostInputCancel);
        CHECK_FALSE(panel.editing());
        press(HostInputConfirm);
        press(HostInputRight);
        press(HostInputConfirm);
        CHECK(game.roster.formation == FormationKind::Attack);
        CHECK(panel.update(game, HostInputCancel, 0));
    }
    SUBCASE("Shop, item use and inn affect the same purse and party") {
        game.shop.entries.push_back({kHerb, 8, 1});
        panel.open(game, Activity::Shop);
        press(HostInputConfirm);
        press(HostInputConfirm);
        CHECK(game.inventory.zenny == 92);
        CHECK(game.inventory.items.at(kHerb) == 1);
        stats.hp = 5;
        panel.open(game, Activity::Items);
        press(HostInputDown);
        press(HostInputConfirm);
        CHECK(stats.hp == 45);
        CHECK_FALSE(game.inventory.items.contains(kHerb));
        panel.open(game, Activity::Inn);
        press(HostInputConfirm);
        CHECK(game.inventory.zenny == 80);
        CHECK(stats.hp == stats.max_hp);
    }
    SUBCASE("Field inns charge the posted rate once for the entire party") {
        const auto second = registry.create();
        auto& reserve = registry.emplace<ActorStats>(second);
        game.roster.reserve.push_back(second);
        stats.hp = 5;
        reserve.hp = 8;
        panel.open(game, Activity::Inn, 20);
        press(HostInputConfirm);
        CHECK(game.inventory.zenny == 100);
        CHECK(stats.hp == 5);
        CHECK(reserve.hp == 8);
        panel.open(game, Activity::Inn, 3);
        press(HostInputConfirm);
        CHECK(game.inventory.zenny == 70);
        CHECK(stats.hp == stats.max_hp);
        CHECK(reserve.hp == reserve.max_hp);
        panel.open(game, Activity::Inn, 0);
        press(HostInputConfirm);
        CHECK(game.inventory.zenny == 70);
    }
    SUBCASE("Flier overrides active Coupons only at shops six and seven") {
        std::vector<Shop> shops(9);
        for (auto& store : shops) store.slots.emplace_back(0, 3);
        game.stores = shops;
        game.shop.entries.push_back({kHerb, 19, 1});
        const auto coupon = item_id(3, 27);
        game.inventory.items[coupon] = 1;
        panel.open(game, Activity::Shop, 6);
        press(HostInputConfirm);
        CHECK(game.inventory.zenny == 81);
        stats.equipment.push_back({"accessory2"_id, coupon});
        panel.open(game, Activity::Shop, 6);
        press(HostInputConfirm);
        CHECK(game.inventory.zenny == 66);
        game.inventory.items[item_id(4, 1)] = 1;
        for (const auto store : {6u, 7u, 8u}) {
            panel.open(game, Activity::Shop, store);
            press(HostInputConfirm);
        }
        CHECK(game.inventory.zenny == 25);
        CHECK(game.inventory.items.at(kHerb) == 5);
    }
    SUBCASE("Antique offers respect the item category and both ends of the collectible range") {
        for (const auto id : {42u, 43u, 54u, 55u}) {
            const auto key = item_id(0, id);
            const auto quote = shop_price(game.world, {key, 17, 1}, true, ShopRate::Antiques);
            CHECK(quote == ((id == 43 || id == 54) ? 850 : 8));
        }
        CHECK(shop_price(game.world, {item_id(3, 43), 17, 1}, true, ShopRate::Antiques) == 8);
        const auto vase = item_id(0, 43);
        game.inventory.items[vase] = 2;
        REQUIRE(shop_sell_item(game.world, game.inventory, vase, 1, 17, ShopRate::Antiques));
        CHECK(game.inventory.zenny == 950);
        game.inventory.zenny = std::numeric_limits<i64>::max() - 3;
        CHECK_FALSE(shop_sell_item(game.world, game.inventory, vase, 1, 17, ShopRate::Antiques));
        CHECK(game.inventory.items.at(vase) == 1);
        game.shop.entries.push_back({vase, std::numeric_limits<i64>::max(), 2});
        CHECK_FALSE(shop_buy_item(game.world, game.inventory, game.shop, vase, 2));
        CHECK(game.shop.entries.front().stock == 2);
    }
    SUBCASE("Area merchants sell the specified table and keep permanent offers") {
        const std::vector<Shop> stores{{{{0, 88}}}, {{{0, 3}}}};
        game.stores = stores;
        game.shop.entries = {{kHerb, 10, 1}, {kSkillInk, 25, 1}};
        panel.open(game, Activity::Shop, 0);
        press(HostInputConfirm);
        press(HostInputConfirm);
        CHECK(game.inventory.zenny == 50);
        CHECK(game.inventory.items.at(kSkillInk) == 2);
        CHECK_FALSE(game.inventory.items.contains(kHerb));
        panel.open(game, Activity::Shop, 1);
        press(HostInputConfirm);
        CHECK(game.inventory.items.at(kHerb) == 1);
    }
    SUBCASE("A catalog catch is kept in inventory until sold") {
        const std::vector<Item> catalog{
            {.name = "Worm", .id = 28, .category = 3, .price = 20, .pwr = 0, .def = 0, .agl = 0, .slot = 10},
            {.name = "Wooden Rod", .id = 46, .category = 3, .price = 40, .pwr = 0, .def = 0, .agl = 0, .slot = 11},
            {.name = "Jellyfish",
             .id = 56,
             .category = 0,
             .price = 10,
             .pwr = 0,
             .def = 0,
             .agl = 0,
             .effect = 416,
             .magnitude = 20},
        };
        game.catalog = catalog;
        const auto fish = item_id(0, 56);
        game.inventory.items[item_id(3, 28)] = 1;
        game.inventory.items[item_id(3, 46)] = 1;
        const auto lure = item_id(3, 28);
        SUBCASE("A failed cast consumes just the equipped lure") {
            game.inventory.items[lure] = 2;
            panel.open(game, Activity::Fishing);
            const auto snap = [&](f32 until_peak = 2.f * std::numbers::pi_v<f32> / 3.f - 1.5f) {
                // Reach maximum cast distance, then pull without easing off.
                REQUIRE_FALSE(panel.update(game, HostInputConfirm, until_peak));
                for (int tap = 0; tap < 6; ++tap) REQUIRE_FALSE(panel.update(game, HostInputConfirm, .25f));
                CHECK(render().status_banner.contains("snapped"));
            };
            panel.set_keep_lures(true);
            snap(std::numbers::pi_v<f32> / 6.f);
            CHECK(game.inventory.items.at(lure) == 2);
            panel.set_keep_lures(false);
            snap();
            CHECK(game.inventory.items.at(lure) == 1);
            snap();
            CHECK_FALSE(game.inventory.items.contains(lure));
            CHECK(game.inventory.items.at(item_id(3, 46)) == 1);
            press(HostInputConfirm);
            CHECK(render().status_banner.contains("tackle"));
            return;
        }
        SUBCASE("A landed catch preserves the lure") {
            game.shop.entries.push_back({fish, 10, 1});
            panel.open(game, Activity::Fishing);
            press(HostInputConfirm);
            for (usize i = 0; i < 8 && !game.inventory.items.contains(fish); ++i) {
                REQUIRE_FALSE(panel.update(game, HostInputConfirm, .25f));
                REQUIRE_FALSE(panel.update(game, HostInputNone, .05f));
                REQUIRE_FALSE(panel.update(game, HostInputNone, .20f));
            }
            CHECK(render().status_banner.contains("Jellyfish"));
            CHECK(game.inventory.items.at(fish) == 1);
            CHECK(game.inventory.zenny == 100);
            panel.open(game, Activity::Shop);
            press(HostInputDown);
            press(HostInputConfirm);
            CHECK(game.inventory.zenny == 105);
            CHECK_FALSE(game.inventory.items.contains(fish));
            CHECK(game.inventory.items.at(lure) == 1);
        }
    }
    SUBCASE("Equipment honors retail eligibility, slots, and consumable restrictions") {
        const std::vector<Item> catalog{
            {.name = "Shield",
             .id = 4,
             .category = 2,
             .price = 60,
             .pwr = 0,
             .def = 2,
             .agl = 0,
             .slot = 2,
             .eligible = 1,
             .effect = 2},
        };
        game.catalog = catalog;
        const auto shield = item_id(2, 4);
        game.items.add({shield, "Shield", ItemCategory::Armor});
        game.inventory.items[shield] = 1;
        stats.hp = 5;
        panel.open(game, Activity::Items);
        press(HostInputDown);
        press(HostInputConfirm);
        CHECK(stats.hp == 5);
        auto& name = registry.emplace<MemberName>(actor, "Nina");
        name.alias = "Ryu";
        panel.open(game, Activity::Equipment);
        press(HostInputDown);
        press(HostInputConfirm);
        CHECK(game.inventory.items.at(shield) == 1);
        CHECK(stats.equipment.empty());
        name.name = "Ryu";
        name.alias = "Nina";
        panel.open(game, Activity::Equipment);
        press(HostInputDown);
        press(HostInputConfirm);
        REQUIRE(stats.equipment.size() == 1);
        CHECK(stats.equipment.front().slot_id == "shield"_id);
        CHECK_FALSE(game.inventory.items.contains(shield));
    }
    SUBCASE("Changing equipment returns the previous item to inventory") {
        game.items.add({3, "Sword", ItemCategory::Weapon});
        game.items.add({4, "Blade", ItemCategory::Weapon});
        game.inventory.items[3] = 1;
        panel.open(game, Activity::Equipment);
        press(HostInputDown);
        press(HostInputConfirm);
        game.inventory.items[4] = 1;
        panel.open(game, Activity::Equipment);
        press(HostInputDown);
        press(HostInputConfirm);
        REQUIRE(stats.equipment.size() == 1);
        CHECK(stats.equipment.front().item_proto_id == 4);
        CHECK(game.inventory.items.at(3) == 1);
        CHECK_FALSE(game.inventory.items.contains(4));
    }
    SUBCASE("Master training unlocks an ability that a second member learns through Skill Ink") {
        game.masters.register_defaults();
        game.inventory.items[kSkillInk] = 1;
        panel.open(game, Activity::Master);
        press(HostInputDown);
        press(HostInputConfirm);
        press(HostInputRight);
        CHECK_FALSE(registry.all_of<Apprenticeship>(actor));
        press(HostInputConfirm);
        CHECK(registry.get<Apprenticeship>(actor).master_id == "bunyan");
        REQUIRE(grant_experience(game.world, actor, xp_required_for_level(3), {}, game.masters) == 2);
        const auto second = registry.create();
        registry.emplace<ActorStats>(second);
        game.roster.active.push_back(second);
        panel.open(game, Activity::Skills);
        press(HostInputDown);
        press(HostInputConfirm);
        CHECK_FALSE(game.inventory.items.contains(kSkillInk));
        press(HostInputUp);
        press(HostInputConfirm);
        press(HostInputRight);
        press(HostInputConfirm);
        press(HostInputDown);
        press(HostInputConfirm);
        REQUIRE(registry.all_of<AbilityBook>(second));
        CHECK(has_ability(registry.get<AbilityBook>(second), 2001));
    }
    SUBCASE("Village jobs and progress persist after leaving the menu") {
        panel.open(game, Activity::FairyVillage);
        press(HostInputDown);
        press(HostInputConfirm);
        press(HostInputRight);
        press(HostInputConfirm);
        press(HostInputUp);
        press(HostInputConfirm);
        panel.open(game, Activity::FairyVillage);
        auto frame = render();
        CHECK(std::ranges::count(frame.labels, "Clearing", &RenderLabel::text) == 3);
        CHECK(std::ranges::any_of(frame.labels,
                                  [](const auto& text) { return text.text.starts_with("Day 1    Food 10"); }));
    }
    SUBCASE("Shisu reserves ingredients until a kneaded meal is served") {
        game.inventory.items = {{item_id(0, 77), 1}, {item_id(0, 35), 9}, {item_id(0, 36), 2}, {item_id(0, 86), 4}};
        panel.open(game, Activity::Minigame);
        press(HostInputConfirm);
        for (auto quantity : {1, 9, 2, 4}) {
            for (int i = 0; i < quantity; ++i) press(HostInputConfirm);
            press(HostInputDown);
        }
        press(HostInputDown);
        press(HostInputConfirm);
        CHECK(game.inventory.items.size() == 4);
        press(HostInputUp);
        press(HostInputConfirm);
        press(HostInputDown);
        press(HostInputConfirm);
        CHECK(game.inventory.items.empty());
        press(HostInputCancel);
        press(HostInputDown);
        press(HostInputConfirm);
        press(HostInputConfirm);
        press(HostInputConfirm);
        press(HostInputDown);
        press(HostInputConfirm);
        press(HostInputConfirm);
        press(HostInputUp);
        for (int i = 0; i < 3; ++i) press(HostInputConfirm);
        CHECK(render().status_banner.contains("oasis"));
    }
    SUBCASE("Vinegar well lowers, fills and lifts the same length of rope") {
        const auto vinegar = item_id(0, 36);
        game.items.add({vinegar, "Vinegar", ItemCategory::Consumable});
        panel.open(game, Activity::Minigame);
        for (int i = 0; i < 3; ++i) press(HostInputDown);
        press(HostInputConfirm);
        int depth = 0;
        do {
            press(HostInputConfirm);
            ++depth;
        } while (depth < 8 && !render().status_banner.contains("Splash"));
        REQUIRE(render().status_banner.contains("Splash"));
        for (int i = 0; i < 2; ++i) {
            press(HostInputLeft);
            press(HostInputRight);
        }
        for (int i = 0; i < depth; ++i) press(HostInputUp);
        CHECK(game.inventory.items.at(vinegar) == 1);
    }
    SUBCASE("Casino digits count hits separately from blows and draw without replacement") {
        VillageCasino casino;
        casino.shuffle();
        auto deck = casino.deck;
        std::ranges::sort(deck);
        for (usize i = 0; i < deck.size(); ++i) CHECK(deck[i] == i + 1);
        casino.digits = {casino.deck[0], casino.deck[2], casino.deck[1]};
        const auto [hits, blows] = casino.compare_digits();
        CHECK(hits == 1);
        CHECK(blows == 2);
        panel.open(game, Activity::Minigame);
        press(HostInputUp);
        press(HostInputConfirm);
        press(HostInputConfirm);
        CHECK(render().status_banner.contains("Zenny"));
        CHECK(game.inventory.zenny == 100);
    }
    SUBCASE("Timed reeling brings a fish ashore") {
        panel.open(game, Activity::Fishing);
        press(HostInputConfirm);
        for (usize i = 0; i < 10 && game.inventory.zenny == 100; ++i) {
            press(HostInputConfirm);
            for (usize tick = 0; tick < 27; ++tick) press(HostInputNone);
        }
        CHECK(game.inventory.zenny > 100);
        CHECK(render().status_banner.contains("points"));
    }
}

TEST_CASE("rpg_systems_parity_test: priority_05_progression_shop_master_skill_ink_camp_and_reload") {
    // End-to-end deterministic check of Priority 05:
    // join -> equip (+ preview + Spirit/Shaman's Ring AP discount) -> buy/sell (Standard/Coupons/Flier/Antiques)
    // -> apprentice -> earn XP & Master lesson -> record with Skill Ink -> transfer to ally -> rest (Inn/Camp) ->
    // reload.
    SimWorld world;
    register_rpg_pipelines(world);

    ItemCatalog catalog;
    const u64 kSword = item_id(2, 1);
    const u64 kShield = item_id(3, 1);
    const u64 kSpiritRing = item_id(3, compat::kAccessorySpiritRing);
    const u64 kShamansRing = item_id(3, compat::kAccessoryShamansRing);
    const u64 kCoupons = item_id(3, 27);
    const u64 kHerbItem = item_id(1, 1);
    const u64 kInkItem = item_id(1, 20);
    catalog.add(ItemDef{kSword, "BroadSword", ItemCategory::Weapon, 160, 0, 12, 0, -2, 0, 0xFFu});
    catalog.add(ItemDef{kShield, "Buckler", ItemCategory::Armor, 120, 0, 0, 8, -1, 0, 0xFFu});
    catalog.add(ItemDef{kSpiritRing, "Spirit Ring", ItemCategory::Accessory, 1000, 0, 0, 2, 0, 0, 0xFFu});
    catalog.add(ItemDef{kShamansRing, "Shaman's Ring", ItemCategory::Accessory, 800, 0, 0, 1, 0, 0, 0xFFu});
    catalog.add(ItemDef{kCoupons, "Coupons", ItemCategory::Accessory, 10, 0, 0, 0, 0, 0, 0xFFu});
    catalog.add(ItemDef{kHerbItem, "Herb", ItemCategory::Consumable, 16, 0, 0, 0, 0, 0, 0xFFu});
    catalog.add(ItemDef{kInkItem, "Skill Ink", ItemCategory::Consumable, 50, 0, 0, 0, 0, 0, 0xFFu});

    PartyRoster roster;
    const auto ryu = world.registry().create();
    world.registry().emplace<MemberName>(ryu, "Ryu");
    auto& ryu_st = world.registry().emplace<ActorStats>(ryu);
    ryu_st.level = 1u;
    ryu_st.hp = 14;
    ryu_st.max_hp = 20;
    ryu_st.ap = 6;
    ryu_st.max_ap = 12;
    ryu_st.pwr = 10;
    ryu_st.def = 8;
    ryu_st.agl = 9;
    ryu_st.intel = 7;
    world.registry().emplace<CharacterProgression>(ryu);
    auto& ryu_book = world.registry().emplace<AbilityBook>(ryu);
    party_add_member(world, roster, ryu, true);

    const auto nina = world.registry().create();
    world.registry().emplace<MemberName>(nina, "Nina");
    auto& nina_st = world.registry().emplace<ActorStats>(nina);
    nina_st.level = 1u;
    nina_st.hp = 10;
    nina_st.max_hp = 16;
    nina_st.ap = 8;
    nina_st.max_ap = 18;
    nina_st.pwr = 6;
    nina_st.def = 6;
    nina_st.agl = 11;
    nina_st.intel = 14;
    world.registry().emplace<CharacterProgression>(nina);
    auto& nina_book = world.registry().emplace<AbilityBook>(nina);
    party_add_member(world, roster, nina, true);

    Inventory inv;
    inv.zenny = 1000;
    inv.items[kInkItem] = 2;
    inv.items[kSpiritRing] = 1;
    inv.items[kShamansRing] = 1;

    // 1. Shop Buy & Sell with exact Standard/Coupons/Flier/Antiques deltas.
    ShopStock shop{"mcneil.shop"_id, {{kSword, 160, 5}, {kShield, 120, 5}, {kHerbItem, 16, 20}}};
    REQUIRE(shop_buy_item(world, inv, shop, kSword, 1, ShopRate::Standard));
    CHECK(inv.zenny == 840);
    CHECK(inv.items[kSword] == 1);
    REQUIRE(shop_buy_item(world, inv, shop, kShield, 1, ShopRate::Coupons)); // 80% of 120 = 96
    CHECK(inv.zenny == 744);
    CHECK(inv.items[kShield] == 1);
    REQUIRE(shop_buy_item(world, inv, shop, kHerbItem, 2, ShopRate::Flier)); // 70% of 16 = 11 * 2 = 22
    CHECK(inv.zenny == 722);
    CHECK(inv.items[kHerbItem] == 2);
    REQUIRE(shop_sell_item(world, inv, kHerbItem, 1, 16, ShopRate::Standard)); // 50% of 16 = 8
    CHECK(inv.zenny == 730);
    CHECK(inv.items[kHerbItem] == 1);

    // 2. Equip + preview + Spirit Ring / Shaman's Ring AP cost reduction.
    const auto preview = preview_equip_stats(world, ryu, "weapon"_id, kSword, catalog);
    CHECK(preview.delta_pwr == 12);
    CHECK(preview.delta_agl == -2);
    REQUIRE(equip_item(world, ryu, "weapon"_id, kSword, inv, catalog));
    REQUIRE(equip_item(world, ryu, "shield"_id, kShield, inv, catalog));
    REQUIRE(equip_item(world, ryu, StrId{"Spirit Ring"}, kSpiritRing, inv, catalog));
    REQUIRE(equip_item(world, nina, StrId{"Shaman's Ring"}, kShamansRing, inv, catalog));
    CHECK_FALSE(inv.items.contains(kSword));
    const auto eff = compute_effective_stats(world, ryu, catalog, FormationKind::Default, 0);
    CHECK(eff.pwr == 22);
    CHECK(eff.def == 18);                                  // 8 + 8 (shield) + 2 (Spirit Ring)
    CHECK(eff.agl == 6);                                   // 9 - 2 (sword) - 1 (shield)
    CHECK(compat::ability_ap_cost(7u, true, false) == 4u); // Spirit Ring: (7+1)/2 = 4
    CHECK(compat::ability_ap_cost(7u, false, true) == 6u); // Shaman's Ring: ceil(21/4) = 6

    // 3. Apprentice to Bunyan (+2 HP, -2 AP, +2 PWR, +1 DEF, 0 AGL, -2 INT, lesson 2001 at 2 levels)
    MasterCatalog masters;
    masters.register_defaults();
    const auto mentor = world.registry().create();
    apprentice_to_master(world, ryu, mentor, "bunyan");
    const GrowthProfile growth{4, 2, 2, 1, 1, 1, 100};
    const i64 spent_hp_before = ryu_st.hp;
    const i64 spent_ap_before = ryu_st.ap;
    const u32 gained = grant_experience(world, ryu, 300, growth, masters); // Lv 1 -> Lv 3 (+2 levels)
    CHECK(gained == 2u);
    CHECK(ryu_st.level == 3u);
    CHECK(ryu_st.max_hp == 20 + 2 * (4 + 2)); // 32
    CHECK(ryu_st.max_ap == 12 + 2 * 0);       // 2 - 2 = 0 clamped
    CHECK(ryu_st.pwr == 10 + 2 * (2 + 2));    // 18
    CHECK(ryu_st.def == 8 + 2 * (1 + 1));     // 12
    CHECK(ryu_st.intel == 7 + 2 * 0);         // 1 - 2 = -1 -> 0 clamped
    // Char_ApplyLevelUps raises max capacity without restoring spent HP/AP.
    CHECK(ryu_st.hp == spent_hp_before);
    CHECK(ryu_st.ap == spent_ap_before);
    CHECK(has_ability(ryu_book, 2001u)); // Bunyan milestone lesson claimed!

    // 4. Transfer learned lesson skill from Ryu to Nina using Skill Ink.
    SkillInkBank notes;
    REQUIRE(record_skill_with_ink(ryu_book, notes, inv, 2001u, kInkItem));
    CHECK(inv.items[kInkItem] == 1);
    CHECK(notes.stored_skills.contains(2001u));
    REQUIRE(inoculate_skill(nina_book, notes, 2001u));
    CHECK(has_ability(nina_book, 2001u));

    // 5. Inn Rest (deducts Zenny, restores HP/AP) & Camp Rest/Talk (free).
    REQUIRE(inn_rest_for_total(world, roster, inv, 40));
    CHECK(inv.zenny == 690);
    CHECK(ryu_st.hp == ryu_st.max_hp);
    CHECK(ryu_st.ap == ryu_st.max_ap);
    CHECK(nina_st.hp == nina_st.max_hp);
    CampSession camp;
    FieldArea area{"area024", 40, 40, Vec3{10.f, 0.f, 10.f}};
    enter_camp(camp, area);
    ryu_st.hp = 5;
    camp_rest_and_talk(world, camp, roster, "Nina"_id);
    CHECK(ryu_st.hp == ryu_st.max_hp);
    CHECK(camp.active);
    exit_camp(camp, area);
    CHECK_FALSE(camp.active);

    // 6. SaveDiary capture & fresh-world reload preserves every delta.
    DragonGeneBank genes;
    const SaveDiary saved = capture_save_diary(world, area, roster, inv, notes, genes);
    SimWorld reloaded_world;
    FieldArea reloaded_area{};
    PartyRoster reloaded_roster{};
    Inventory reloaded_inv{};
    SkillInkBank reloaded_notes{};
    DragonGeneBank reloaded_genes{};
    REQUIRE(restore_save_diary(reloaded_world, saved, reloaded_area, reloaded_roster, reloaded_inv, reloaded_notes,
                               reloaded_genes));
    CHECK(reloaded_inv.zenny == 690);
    CHECK(reloaded_inv.items.at(kInkItem) == 1);
    CHECK(reloaded_inv.items.at(kHerbItem) == 1);
    CHECK(reloaded_notes.stored_skills.contains(2001u));
    REQUIRE(reloaded_roster.active.size() == 2u);
    const auto& r_ryu = reloaded_world.registry().get<ActorStats>(reloaded_roster.active[0]);
    CHECK(r_ryu.level == 3u);
    CHECK(r_ryu.max_hp == 32);
    CHECK(r_ryu.equipment.size() == 3u);
    const auto* r_app = reloaded_world.registry().try_get<Apprenticeship>(reloaded_roster.active[0]);
    REQUIRE(r_app != nullptr);
    CHECK(r_app->master_id == "bunyan");
    CHECK(r_app->levels_gained == 2u);
    CHECK(std::ranges::contains(r_app->claimed_skills, 2001u));
}

TEST_CASE("rpg_systems_parity_test: priority_09_side_activities_compat_and_persistence") {
    // 1. Verify ShisuRecipe::balanced() matches verbatim Shisu_ScoreDish >= 51 across representative recipes.
    for (u32 fish : {9u, 11u, 13u, 16u}) {
        for (u32 seeds : {4u, 9u, 12u, 16u}) {
            for (u32 vin : {0u, 2u, 4u}) {
                for (u32 root : {0u, 3u, 6u}) {
                    for (u32 kneads : {1u, 2u, 4u}) {
                        ShisuRecipe r{};
                        r.portions = {fish, seeds, vin, root};
                        r.kneads = kneads;
                        const u8 score = bof3::compat::shisu_score_dish(static_cast<i32>(fish), static_cast<i32>(seeds),
                                                                        static_cast<i32>(vin), static_cast<i32>(root),
                                                                        static_cast<i32>(kneads));
                        CHECK(r.balanced() == (score >= 51u));
                    }
                }
            }
        }
    }

    // 2. Verify DesertNavigation exact retail star path: North x2 -> West x2 -> North x3 reaches (-2, 5) Oasis.
    DesertNavigation desert{};
    CHECK_FALSE(desert.reached_oasis);
    desert.walk_night(0u);
    desert.walk_night(0u);
    CHECK(desert.position == Vec2{0.0f, 2.0f});
    desert.walk_night(1u);
    desert.walk_night(1u);
    CHECK(desert.position == Vec2{-2.0f, 2.0f});
    desert.walk_night(0u);
    desert.walk_night(0u);
    CHECK_FALSE(desert.reached_oasis);
    desert.walk_night(0u);
    CHECK(desert.position == Vec2{-2.0f, 5.0f});
    CHECK(desert.reached_oasis);
    CHECK(desert.nights_elapsed == 7u);

    // 3. Verify Fishing_CatchScore and Fairy_UpdateFoodStock compat boundaries.
    CHECK(bof3::compat::fishing_catch_score(60u, 1000u, 60u) == 1000);
    CHECK(bof3::compat::fishing_catch_score(60u, 1000u, 30u) == 500);
    CHECK(bof3::compat::shisu_get_topping_size(37u) == 9);
    CHECK(bof3::compat::shisu_get_topping_size(68u) == 16);

    FairyVillageState village{};
    village.init_default_commu_scenes();
    village.add_fairy("F1", FairyJob::Hunting);
    village.add_fairy("F2", FairyJob::Building);
    for (int d = 0; d < 4; ++d) village.step_village_tick();
    CHECK(village.generation_ticks == 4u);
    CHECK(village.built_room_count() >= 1u);
}

} // namespace
