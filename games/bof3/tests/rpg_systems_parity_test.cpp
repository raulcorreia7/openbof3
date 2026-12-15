#include <bof3/rpg_systems.hpp>
#include <engine/sim/luau_host.hpp>

#include "../src/activities.hpp"
#include "../src/session.hpp"

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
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
    SUBCASE("Changing equipment returns the previous item to inventory") {
        game.items.add({3, "Sword", ItemCategory::Weapon});
        game.items.add({4, "Blade", ItemCategory::Weapon});
        game.inventory.items[3] = 1;
        panel.open(game, Activity::Equipment);
        press(HostInputDown);
        press(HostInputConfirm);
        game.inventory.items[4] = 1;
        panel.open(game, Activity::Equipment);
        press(HostInputUp);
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

} // namespace
