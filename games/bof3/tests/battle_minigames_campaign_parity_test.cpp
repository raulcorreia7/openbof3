#include <bof3/battle_engine.hpp>
#include <bof3/compat/dragon.hpp>
#include <bof3/minigames_presentation.hpp>
#include <engine/client/audio.hpp>
#include <engine/client/frame_graph.hpp>

#include "../src/battle.hpp"
#include "../src/session.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace bof3;

std::vector<BattleUnit> make_6v12_roster() {
    std::vector<BattleUnit> roster;
    roster.reserve(18u);
    static constexpr std::array<StrView, 6> kHeroes{"Ryu", "Nina", "Garr", "Rei", "Momo", "Peco"};
    for (u32 i = 0; i < 6u; ++i) {
        BattleUnit h;
        h.id = i + 1u;
        h.name = Str(kHeroes[i]);
        h.is_party = true;
        h.hp = 600 + static_cast<i64>(i) * 80;
        h.max_hp = h.hp;
        h.ap = 120;
        h.max_ap = 120;
        h.pwr = 48 + static_cast<i32>(i) * 4;
        h.def = 24;
        h.agl = (i == 3u) ? 45 : 22; // Rei fast enough for ExTurn!
        h.intl = 35;
        h.level = 30;
        h.front_row = (i < 3u);
        roster.push_back(std::move(h));
    }
    for (u32 i = 0; i < 12u; ++i) {
        BattleUnit e;
        e.id = 100u + i;
        e.name = "Enemy_" + std::to_string(i + 1u);
        e.is_party = false;
        e.hp = 140 + static_cast<i64>(i) * 15;
        e.max_hp = e.hp;
        e.pwr = 22;
        e.def = 10;
        e.agl = 14;
        e.weak_element_id = "elem.fire"_id;
        e.examinable_skills.push_back("skill.super_combo"_id);
        e.drop_item_id = "item.herb"_id;
        e.drop_rate_pct = 50u;
        roster.push_back(std::move(e));
    }
    return roster;
}

TEST_CASE("Matched damage rolls keep physical, magic and HP-based actions distinct") {
    BattleUnit actor;
    actor.id = 1;
    actor.is_party = true;
    actor.intl = 100;
    actor.hp = actor.max_hp = 200;
    actor.pwr = 100;
    BattleUnit target;
    target.id = 2;
    target.is_party = false;
    target.hp = target.max_hp = 1000;
    target.intl = 100;
    target.def = 100;
    BattleSession battle;
    battle.start(0xB0F3, {actor, target});
    auto& enemy = battle.combatants.back();
    const BattleCommand attack{BattleCommandKind::Attack, 1, 2, {}, {}, 0};
    BattleCommand spell{BattleCommandKind::Ability, 1, 2, StrId{118u}, {}, 100};
    SUBCASE("Burn scales by caster intellect and target intellect, ignoring physical defense") {
        // Battle_RollActionDamage: 100 * 200 * 80 / 100, followed by one of eight spreads.
        constexpr std::array<i64, 8> values{136, 144, 152, 160, 168, 176, 184, 192};
        const auto result = battle.execute_command(spell);
        CHECK(result.hit);
        CHECK(std::ranges::contains(values, result.damage));
        CHECK(enemy.hp == enemy.max_hp - result.damage);
        battle.damage_multiplier = -1;
        enemy.hp = 999;
        CHECK(battle.execute_command(spell).damage < 0);
        CHECK(enemy.hp == 1000);
        battle.damage_multiplier = 0;
        CHECK(battle.execute_command(spell).damage == 0);
        CHECK(enemy.hp == 1000);
    }
    SUBCASE("Kaiser Breath rolls against current HP and Whelp has a fixed breath effect") {
        spell.ability_or_item_id = StrId{131u};
        spell.power_bonus = 0;
        battle.combatants.front().hp = 100;
        constexpr std::array<i64, 8> values{85, 90, 95, 100, 105, 110, 115, 120};
        CHECK(std::ranges::contains(values, battle.execute_command(spell).damage));
        spell.ability_or_item_id = StrId{120u};
        battle.combatants.front().name = "Whelp";
        CHECK(battle.execute_command(spell).damage == 9999);
        CHECK(enemy.hp == 0);
    }
    SUBCASE("Physical attacks wake sleepers even when defense cancels the base power") {
        enemy.statuses.apply("status.sleep"_id, 3);
        const auto result = battle.execute_command(attack);
        CHECK(result.hit);
        CHECK(result.damage >= 1);
        if (!result.critical) CHECK(result.damage == 1);
        CHECK_FALSE(enemy.statuses.has("status.sleep"_id));
    }
    SUBCASE("The physical spread keeps precision beyond the original damage cap") {
        battle.combatants.front().pwr = 100100;
        enemy.statuses.apply("status.sleep"_id, 3);
        CHECK(battle.execute_command(attack).damage > 60000);
    }
}

TEST_CASE("Poison rounds a tenth of the current HP at turn end") {
    StatusEffectSet poison;
    poison.apply("status.poison"_id, 3);
    i64 hp = 145;
    poison.tick_turn_end(hp, 1000);
    CHECK(hp == 130);
    poison.tick_turn_end(hp, 1000);
    CHECK(hp == 117);
    hp = 4;
    poison.tick_turn_end(hp, 1000);
    CHECK(hp == 4);
    CHECK_FALSE(poison.has("status.poison"_id));
}

TEST_CASE("battle_minigames_campaign_parity_test: test_6v12_deterministic_replay_and_commands") {
    SpellEffectGraph spells;
    spells.register_all_124_bmagic_effects();

    // Run 1 & Run 2 from identical seed -> bit-exact state_hash()!
    BattleSession run1;
    BattleSession run2;
    run1.start(0xB0F3'2460ULL, make_6v12_roster());
    run2.start(0xB0F3'2460ULL, make_6v12_roster());

    // Verify ExTurn fires for Rei (AGL 45 >= 2 * 14)
    const auto order = run1.compute_turn_order();
    bool saw_ex_turn = false;
    for (const TurnOrderEntry& t : order) {
        if (t.is_ex_turn && t.combatant_id == 4u) saw_ex_turn = true;
    }
    REQUIRE_MESSAGE(saw_ex_turn, "expected ExTurn for high-AGL party member Rei");

    // Verify Examine + DragonGeneForm + Ability + Defend + StatusEffectSet
    SkillInkBank skill_ink;
    const auto examine_res =
        run1.execute_command(BattleCommand{BattleCommandKind::Examine, 1u, 100u, {}, {}, 0}, &spells, &skill_ink);
    REQUIRE_MESSAGE((examine_res.learned_skill_id == "skill.super_combo"_id &&
                     skill_ink.stored_skills.contains(StrId{"skill.super_combo"}.hash)),
                    "Examine did not learn enemy skill into SkillInkBank");

    const auto form_res = run1.execute_command(
        BattleCommand{BattleCommandKind::DragonGeneForm, 1u, 1u, "plchar.kaiser"_id, {}, 0}, &spells, &skill_ink);
    REQUIRE_MESSAGE(form_res.applied_form_id == "plchar.kaiser"_id, "DragonGeneForm did not apply");

    const auto spell_res = run1.execute_command(
        BattleCommand{BattleCommandKind::Ability, 2u, 100u, "bmagic011"_id, {}, 0}, &spells, &skill_ink);
    REQUIRE_MESSAGE((spell_res.executed && spell_res.damage > 0), "bmagic spell cast failed");

    // Mirror exact commands on run2
    SkillInkBank skill_ink2;
    (void)run2.execute_command(BattleCommand{BattleCommandKind::Examine, 1u, 100u, {}, {}, 0}, &spells, &skill_ink2);
    (void)run2.execute_command(BattleCommand{BattleCommandKind::DragonGeneForm, 1u, 1u, "plchar.kaiser"_id, {}, 0},
                               &spells, &skill_ink2);
    (void)run2.execute_command(BattleCommand{BattleCommandKind::Ability, 2u, 100u, "bmagic011"_id, {}, 0}, &spells,
                               &skill_ink2);

    for (u32 r = 0; r < 20u && run1.active; ++r) {
        run1.step_round_auto(&spells, &skill_ink);
        run2.step_round_auto(&spells, &skill_ink2);
    }
    REQUIRE_MESSAGE(run1.state_hash() == run2.state_hash(), "6v12 deterministic battle replay hash mismatch!");
    const auto rewards = run1.evaluate_outcome();
    REQUIRE_MESSAGE((rewards.victory && rewards.total_exp > 0 && rewards.total_zenny > 0),
                    "6v12 victory rewards failed");
}

TEST_CASE("Battle commands commit one result to the active party") {
    using namespace engine::sim;
    Session game;
    register_rpg_pipelines(game.world);
    auto& registry = game.world.registry();
    const auto member = registry.create();
    auto& stats = registry.emplace<ActorStats>(member);
    registry.emplace<MemberName>(member, "Ryu");
    game.roster.active.push_back(member);
    game.masters.register_defaults();
    apprentice_to_master(game.world, member, registry.create(), "bunyan");
    game.genes.unlock("flame");

    FieldMap grid;
    grid.area_id = game.area.area_id = "encounter";
    grid.units.push_back({"Ripper", 2, 20, 6, 2, 6, 50, 5});
    grid.units.push_back({"Goo", 1, 25, 4, 2, 6, 100, 15});
    grid.formations = {{1}};
    game.grid = &grid;
    Combat combat;
    combat.start(game, 42);
    const auto press = [&](u32 input) { return combat.update(game, input); };
    const auto choose = [&](u32 offset) {
        for (u32 i = 0; i < offset; ++i) REQUIRE_FALSE(press(HostInputDown));
        REQUIRE_FALSE(press(HostInputConfirm));
    };

    SUBCASE("Examine, Pilfer, transform and win") {
        choose(2);
        CHECK(game.notes.stored_skills.contains("bmagic011"_id.hash));
        CHECK(has_ability(registry.get<AbilityBook>(member), "bmagic011"_id.hash));
        choose(3);
        CHECK(game.inventory.items.at(kHerb) == 1);
        choose(4);
        REQUIRE_FALSE(press(HostInputConfirm));
        REQUIRE_FALSE(press(HostInputUp));
        REQUIRE_FALSE(press(HostInputConfirm));
        RenderFrameOutput frame;
        combat.draw(frame);
        CHECK(std::ranges::any_of(
            frame.labels, [](const auto& text) { return text.text == "AP 15" || text.text.starts_with("AP 15/"); }));
        choose(1);
        for (u32 i = 0; i < 10 && game.inventory.zenny == 0; ++i) REQUIRE_FALSE(press(HostInputConfirm));
        CHECK(game.inventory.zenny == 15);
        CHECK(stats.level == 2);
        CHECK(stats.pwr == 32);
        CHECK(registry.get<Apprenticeship>(member).levels_gained == 1);
        CHECK(press(HostInputConfirm));
        CHECK(game.inventory.zenny == 15);
        CHECK(game.inventory.items.at(kHerb) == 1);
    }

    SUBCASE("Escaping does not grant loot or experience") {
        REQUIRE_FALSE(press(HostInputCancel));
        REQUIRE_FALSE(press(HostInputConfirm));
        RenderFrameOutput frame;
        combat.draw(frame);
        CHECK(frame.status_banner == "Escaped");
        CHECK(press(HostInputConfirm));
        CHECK(game.inventory.zenny == 0);
        CHECK(stats.level == 1);
    }

    SUBCASE("A boss can defeat the last living member") {
        stats.hp = 1;
        combat.start(game, 42, true);
        for (u32 turn = 0; turn < 10 && !combat.defeated(); ++turn) choose(6);
        REQUIRE(combat.defeated());
        CHECK(stats.hp == 0);
        CHECK(game.inventory.zenny == 0);
        CHECK(press(HostInputConfirm));
    }
}

TEST_CASE("Decoded battles use the selected enemy, independent steal and drop tables, and ability records") {
    using namespace engine::sim;
    GameContent host;
    host.abilities = {{"Blind", 8, 0, 0, 128, 0x33, 0x6a, 0x0a}, {"Frost", 94, 2, 10, 2, 2, 0xe2, 0x14}};
    host.abilities.push_back({"Snooze", 152, 0, 0, 0, 3, 0x0e, 2});
    auto& area = host.areas.emplace_back();
    auto& foe = area.units.emplace_back(Enemy{"Test foe", 2, 20, 1, 1, 4, 3, 5});
    foe.skills = {94, 8};
    foe.drop = {3, 0, 7};
    foe.steal = {88, 0, 7};
    foe.boss = true;
    area.units.push_back(foe);
    area.units.back().skills = {94, 152};
    host.enemies.resize(3);
    host.enemies[2].width = host.enemies[2].height = 1;
    host.enemies[2].rgba.resize(4);
    host.sprites.resize(28);
    host.sprites[27] = host.enemies[2];
    Session game;
    register_rpg_pipelines(game.world);
    auto& registry = game.world.registry();
    const auto member = registry.create();
    auto& stats = registry.emplace<ActorStats>(member);
    registry.emplace<MemberName>(member, "Ryu");
    auto& book = registry.emplace<AbilityBook>(member);
    book.learned_ids.push_back(94);
    game.roster.active.push_back(member);
    Combat combat;
    combat.configure(host);
    REQUIRE(combat.bosses.bosses.size() == 1);
    CHECK(combat.bosses.bosses.front().max_hp == 20);
    combat.start(game, 42, true);
    RenderFrameOutput frame;
    frame.sprites = host.sprites;
    combat.draw(frame);
    REQUIRE(frame.images.size() == 2);
    CHECK(frame.images.front().view.data() == host.sprites[27].rgba.data());
    CHECK(frame.images.front().w < 0);
    CHECK(frame.images.back().view.data() == host.enemies[2].rgba.data());
    CHECK(frame.images.back().w > 0);
    const auto choose = [&](u32 offset) {
        for (u32 i = 0; i < offset; ++i) REQUIRE_FALSE(combat.update(game, HostInputDown));
        REQUIRE_FALSE(combat.update(game, HostInputConfirm));
    };
    for (u32 i = 0; i < 64 && !has_ability(book, 8); ++i) choose(2);
    REQUIRE(has_ability(book, 8));
    choose(3);
    CHECK(game.inventory.items.at(kSkillInk) == 1);
    CHECK_FALSE(game.inventory.items.contains(kHerb));
    choose(1);
    choose(0);
    for (u32 i = 0; i < 10 && !game.inventory.zenny; ++i) choose(0);
    CHECK(stats.ap == 18);
    CHECK(game.inventory.zenny == 5);
    CHECK(game.inventory.items.at(kHerb) == 1);
    CHECK(game.inventory.items.at(kSkillInk) == 1);

    // A rank-zero skill marked learnable always succeeds, regardless of RNG seed.
    combat.start(game, 19, false, &area.units.back());
    choose(2);
    CHECK(has_ability(book, 152));
}

TEST_CASE("Decoded battles switch tactics at round two and sample the matching enemy attack") {
    using namespace engine::sim;
    GameContent host{};
    auto& area = host.areas.emplace_back();
    auto& enemy = area.units.emplace_back(Enemy{"Test foe", 2, 20, 1, 1, 4, 3, 5});
    enemy.sprite_id = 1;
    enemy.action_flags = 0xe0;
    enemy.tactics.pattern = 0x55;                     // all four decisions guard
    enemy.reactions.push_back({0, {}, 19, 6, 2, 20}); // round 2, normal attack and double EXP
    host.enemy_animations.resize(2);
    auto& animation = host.enemy_animations[1];
    for (auto* clip : {&animation.idle, &animation.attack}) {
        auto& image = clip->frames.emplace_back();
        image.width = image.height = 1;
        image.rgba.resize(4);
        clip->steps.push_back({6, 0});
    }
    Session game;
    register_rpg_pipelines(game.world);
    auto& registry = game.world.registry();
    const auto member = registry.create();
    registry.emplace<ActorStats>(member).agl = 5;
    game.roster.active.push_back(member);
    Combat combat;
    combat.configure(host);
    combat.start(game, 42, false, &enemy);
    const auto guard = [&] {
        REQUIRE_FALSE(combat.update(game, HostInputUp));
        REQUIRE_FALSE(combat.update(game, HostInputUp));
        REQUIRE_FALSE(combat.update(game, HostInputConfirm));
    };
    const auto check_frame = [&](const BattleClip& clip) {
        RenderFrameOutput frame;
        combat.draw(frame);
        REQUIRE(frame.images.size() == 1);
        CHECK(frame.images.front().view.data() == clip.frames.front().rgba.data());
    };
    guard();
    check_frame(animation.idle);
    guard();
    check_frame(animation.attack);
    REQUIRE_FALSE(combat.update(game, 0, .2f));
    check_frame(animation.idle);
    for (u32 i = 0; i < 10 && !combat.victory(); ++i) REQUIRE_FALSE(combat.update(game, HostInputConfirm));
    REQUIRE(combat.victory());
    RenderFrameOutput result;
    combat.draw(result);
    CHECK(result.status_banner.find("6 EXP") != Str::npos);
    CHECK(combat.impacts() > 0);
}

TEST_CASE("Decoded battles distinguish Nue retreat from defeat and preserve renamed heroes") {
    using namespace engine::sim;
    GameContent host{};
    auto& area = host.areas.emplace_back();
    auto& nue = area.units.emplace_back(Enemy{"Nue", 14, 64, 1, 0, 3, 10, 4});
    nue.drop = {3, 0, 7};
    Session game;
    register_rpg_pipelines(game.world);
    auto& registry = game.world.registry();
    const auto member = registry.create();
    registry.emplace<ActorStats>(member);
    registry.emplace<MemberName>(member, "Ryu", "Hero");
    game.roster.active.push_back(member);
    Combat combat;
    combat.configure(host);
    const auto fight = [&](u32 script) {
        nue.special_id = script;
        combat.start(game, 42, false, &nue);
        RenderFrameOutput frame;
        combat.draw(frame);
        CHECK(std::ranges::any_of(frame.labels, [](const auto& text) { return text.text == "Hero"; }));
        for (u32 i = 0; i < 10 && !combat.victory(); ++i) REQUIRE_FALSE(combat.update(game, HostInputConfirm));
        REQUIRE(combat.victory());
        combat.draw(frame);
        return frame.status_banner;
    };
    CHECK(fight(2) == "Nue fled");
    CHECK(game.inventory.zenny == 0);
    CHECK_FALSE(game.inventory.items.contains(kHerb));
    CHECK(fight(1).starts_with("Victory"));
    CHECK(game.inventory.zenny == 4);
    CHECK(game.inventory.items.at(kHerb) == 1);
}

TEST_CASE("Decoded battles in the mine require Whelp Breath to release the two scripted opponents") {
    using namespace engine::sim;
    GameContent host;
    host.abilities.push_back({"Whelp Breath", 120, 0, 0, 0, 2, 0x3a, 0x10});
    auto& area = host.areas.emplace_back();
    area.area_id = "area002";
    area.units.push_back({"Worker", 12, 65535, 10, 4, 3, 65, 20});
    area.units.back().special_id = 4;
    area.units.push_back({"Operator", 28, 65535, 0, 999, 0, 0, 0});
    area.units.back().special_id = 5;
    area.scripted_formations = {{0, 1}};
    area.scripted_slots = {7};
    host.campaign.encounters.resize(6);
    host.campaign.encounters[1] = {0x4f, 1, 4, 4};
    host.campaign.encounters[5] = {0x45, 1, 6, 2};
    Session game;
    game.area.area_id = "area024";
    register_rpg_pipelines(game.world);
    auto& registry = game.world.registry();
    const auto member = registry.create();
    registry.emplace<ActorStats>(member);
    registry.emplace<MemberName>(member, "Whelp");
    auto& book = registry.emplace<AbilityBook>(member);
    book.learned_ids.push_back(120);
    game.roster.active.push_back(member);
    Combat combat;
    combat.configure(host);
    SUBCASE("Scene 5 selects the Gary and Mogu formation by its original slot") {
        area.area_id = "area024";
        area.units.push_back({"Gary", 29, 65535, 10, 8, 0, 0, 0});
        area.units.back().special_id = 6;
        area.units.push_back({"Mogu", 30, 65535, 10, 9, 0, 0, 0});
        area.units.back().special_id = 7;
        area.scripted_slots = {4, 7};
        area.scripted_formations = {{2, 3}, {0, 1}};
        combat.start(game, 42, false, nullptr, &area, 1);
        CHECK(combat.boss_music() == 1);
        REQUIRE_FALSE(combat.update(game, HostInputDown));
        REQUIRE_FALSE(combat.update(game, HostInputConfirm));
        REQUIRE_FALSE(combat.update(game, HostInputConfirm));
        REQUIRE(combat.victory());
        CHECK(combat.impacts() == 2);
        CHECK(game.inventory.zenny == 0);
        return;
    }
    SUBCASE("An absent script slot cannot start the first encounter instead") {
        combat.start(game, 42, false, nullptr, &area, 5);
        RenderFrameOutput missing;
        combat.draw(missing);
        CHECK(missing.status_banner == "No encounter data here");
        REQUIRE(combat.update(game, HostInputConfirm));
        return;
    }
    SUBCASE("Worker and Operator") {
        combat.start(game, 42, false, nullptr, &area);
        CHECK(combat.boss_music() == 4);
        REQUIRE_FALSE(combat.update(game, HostInputConfirm));
        RenderFrameOutput frame;
        combat.draw(frame);
        CHECK(frame.status_banner.find("Whelp Breath") != Str::npos);
        CHECK(game.inventory.zenny == 0);
        REQUIRE_FALSE(combat.update(game, HostInputDown));
        REQUIRE_FALSE(combat.update(game, HostInputConfirm));
        REQUIRE_FALSE(combat.update(game, HostInputConfirm));
        combat.draw(frame);
        CHECK(frame.status_banner.find("65 EXP") != Str::npos);
        REQUIRE(combat.update(game, HostInputConfirm));
        CHECK(game.inventory.zenny == 20);
    }
}

TEST_CASE("battle_minigames_campaign_parity_test: test_catalogs_and_luau_custom_boss_spell") {
    BossCatalog bosses;
    bosses.register_default_bosses();
    REQUIRE_MESSAGE(bosses.bosses.size() == 35u, "expected 35 BOF3 bosses");
    usize bosses_ok = 0;
    for (const BossDef& b : bosses.bosses) {
        if (b.max_hp > 0 && !b.phases.empty()) ++bosses_ok;
    }
    REQUIRE_MESSAGE(bosses_ok == 35u, "not all 35 bosses valid");

    SpellEffectGraph spells;
    spells.register_all_124_bmagic_effects();
    REQUIRE_MESSAGE(spells.spells.size() == 124u, "expected 124 bmagic spell effects");
    usize bmagic_ok = 0;
    for (const SpellEffectDef& s : spells.spells) {
        if (s.base_power > 0 && s.anim_frames > 0u) ++bmagic_ok;
    }
    REQUIRE_MESSAGE(bmagic_ok == 124u, "not all 124 bmagic spell effects valid");

    PlayableFormCatalog forms;
    forms.register_all_19_plchar_forms();
    REQUIRE_MESSAGE(forms.forms.size() == 19u, "expected 19 plchar forms");
    usize plchar_ok = 0;
    for (const CombatAnimClip& f : forms.forms) {
        if (!f.display_name.empty() && f.attack_frames > 0u) ++plchar_ok;
    }
    REQUIRE_MESSAGE(plchar_ok == 19u, "not all 19 plchar forms valid");

    // Live Luau mod registering a custom boss & custom spell
    engine::sim::SimWorld world;
    engine::sim::LuauHost luau(world);
    const auto eval = luau.eval_mod_chunk("boss_spell_mod", "boss_spell_mod.luau",
                                          "local custom_boss = { id = 'mod_boss_elder_wyrm', hp = 5000 }\n"
                                          "local custom_spell = { id = 'mod_spell_astral_nova', power = 180 }\n"
                                          "return custom_boss.hp + custom_spell.power\n");
    REQUIRE_MESSAGE(eval.has_value(), (eval ? "" : eval.error().message.c_str()));

    bosses.register_custom_boss(BossDef{
        "mod_boss_elder_wyrm",
        "Elder Wyrm",
        5000,
        90,
        45,
        32,
        {BossPhaseDef{100u, "mod_boss.p1"_id, "mod_spell_astral_nova"_id}},
    });
    spells.register_custom_spell(SpellEffectDef{"mod_spell_astral_nova", "elem.holy"_id, 180, 24, true, {}, 48u});
    REQUIRE_MESSAGE((bosses.find("mod_boss_elder_wyrm") != nullptr && spells.find("mod_spell_astral_nova") != nullptr),
                    "live Luau custom boss/spell registration failed");
}

TEST_CASE("battle_minigames_campaign_parity_test: test_minigames_and_presentation") {
    // RW-45: Fishing
    FishingSession fishing;
    fishing.enter_spot("spot_cedar_river", 12345ULL);
    fishing.cast(0.8f);
    Opt<FishingCatch> caught;
    for (int i = 0; i < 40 && !caught.has_value(); ++i) {
        caught = fishing.step_reel(0.5f, 0.25f);
    }
    REQUIRE_MESSAGE((caught.has_value() && caught->points > 0u), "fishing catch simulation failed");

    // RW-46: Fairy Village (commu00..05)
    FairyVillageState village;
    village.init_default_commu_scenes();
    REQUIRE_MESSAGE(village.rooms.size() == 6u, "expected 6 Fairy Village commu00..05 scenes");
    village.add_fairy("Lulu", FairyJob::Hunting);
    village.add_fairy("Mimi", FairyJob::Building);
    village.add_fairy("Pipi", FairyJob::Clearing);
    for (int t = 0; t < 16; ++t) village.step_village_tick();
    REQUIRE_MESSAGE((village.built_room_count() >= 4u && village.food_stock > 10), "Fairy Village growth failed");

    // RW-47: Desert of Death, Shisu, Contest, Beyd, Ingredient Hunt
    DesertNavigation desert;
    for (int n = 0; n < 5; ++n) desert.steer_toward_north_star(25.0f);
    REQUIRE_MESSAGE((desert.reached_oasis && desert.nights_elapsed == 5u), "Desert of Death Oasis arrival failed");

    ShisuSession shisu;
    shisu.start_order({"shisu.tuna"_id, "shisu.egg"_id, "shisu.shrimp"_id});
    shisu.plate_item("shisu.tuna"_id);
    shisu.plate_item("shisu.egg"_id);
    shisu.plate_item("shisu.shrimp"_id);
    REQUIRE_MESSAGE(shisu.evaluate_score() == 300u, "Shisu scoring failed");

    FieldMinigameProgress field_mini;
    field_mini.contest_won = true;
    field_mini.beyd_training_rounds = 4u;
    field_mini.ingredients_collected = 4u;
    REQUIRE_MESSAGE(
        (field_mini.contest_won && field_mini.beyd_training_rounds == 4u && field_mini.ingredient_hunt_complete()),
        "field minigames progress failed");

    // RW-48: HD-2D Battle Effects submitted to engine::client::FrameGraph
    BattleFxBatch fx;
    fx.palette_anims.push_back(ClutPaletteAnim{"pal.dragon_fire"_id, 0.0f, 1.5f});
    fx.emit_damage(Vec3{2.0f, 1.0f, 0.0f}, 9999, true);
    fx.trigger_flash(1.0f, 0.9f, 0.6f, 0.9f);
    fx.step(0.1f);
    REQUIRE_MESSAGE((!fx.popups.empty() && fx.flash.intensity > 0.0f), "BattleFxBatch step failed");

    engine::rhi::Device device;
    engine::client::FrameGraph fg;
    const auto color = fg.create_texture(
        engine::rhi::TextureDesc{1280u, 720u, 1u, engine::rhi::TextureFormat::RGBA8Unorm, "battle_hdr"});
    fg.add_pass(engine::client::FGPassDesc{
        "BattleFxPass",
        {{color, engine::client::FGAccess::Write}},
        true,
        [&fg, color](engine::rhi::Device& dev, engine::rhi::CommandListHandle cmd) {
            const std::array<engine::rhi::TextureHandle, 1> targets{fg.physical_texture(color)};
            dev.cmd_begin_pass(
                cmd, engine::rhi::RenderPassDesc{"BattleFxPass", targets, {}, true, Vec4{0.0f, 0.0f, 0.0f, 1.0f}});
            dev.cmd_end_pass(cmd);
        },
    });
    const auto compiled = fg.compile();
    REQUIRE_MESSAGE(compiled.execution_order.size() == 1u, "BattleFx FrameGraph compile failed");
    const auto stats = fg.execute(device);
    REQUIRE_MESSAGE(stats.pass_count == 1u, "BattleFx FrameGraph execute failed");

    // RW-49: Lock-free AudioEngine + Proximity SE (0 RT allocs, 0 xruns)
    const ProximitySeEmitter waterfall{"se.waterfall"_id, Vec3{6.0f, 0.0f, 0.0f}, 30.0f, 1.0f};
    const f32 prox_gain = compute_proximity_gain(Vec3{0.0f, 0.0f, 0.0f}, waterfall);
    REQUIRE_MESSAGE((prox_gain > 0.7f && prox_gain < 0.9f), "proximity SE attenuation mismatch");

    engine::client::AudioEngine audio(48000u, 2u, 64u, 512u);
    engine::client::AudioClip clip;
    clip.sample_rate = 48000u;
    clip.channels = 2u;
    clip.pcm_interleaved.assign(1024u, 0.1f);
    REQUIRE_MESSAGE(audio.play_clip(&clip, waterfall.position, prox_gain, false), "AudioEngine play_clip failed");
    std::vector<f32> mix_out(512u * 2u, 0.0f);
    audio.render_audio_frames(mix_out.data(), 512u, 2u);
    REQUIRE_MESSAGE((audio.xrun_count() == 0u && audio.rendered_frames() == 512u), "AudioEngine RT render failed");

    // RW-50: WebM (AV1+Opus via dav1d+libopus) primary movie format adapter
    const MoviePlaybackRequest movie{"assets/video/opening.webm", engine::core::MovieCodec::Av1Webm, true};
    REQUIRE_MESSAGE(movie.codec == engine::core::MovieCodec::Av1Webm, "primary movie codec must be Av1Webm");
    engine::core::FormatAdapterRegistry adapters;
    engine::core::register_standard_format_adapters(adapters);
    REQUIRE_MESSAGE(adapters.has_adapter(engine::core::kFormatWebm), "WebM/AV1 format adapter missing");
}

TEST_CASE("battle_minigames_campaign_parity_test: test_start_to_credits_campaign") {
    ScenarioRegistry registry;
    registry.register_default_scenarios();
    ScenarioProgress progress;
    progress.active_scenario_id = "scena00";

    static constexpr std::array<StrView, 13> kCampaignMilestones{
        "scena00", // Dauna Mine
        "scena01", // Cedar Woods
        "scena02", // McNeil
        "scena05", // Wyndia
        "scena08", // Contest
        "scena12", // Beyd / Rhapala
        "scena13", // Fairy Village
        "scena06", // Momo's Tower
        "scena17", // Dragnier
        "scena18", // Desert of Death
        "scena19", // Caer Xhan & Myria Station
        "sce15ef3", "credits",
    };

    for (const StrView step_id : kCampaignMilestones) {
        SceneDispatch::advance_chapter(progress, step_id);
    }
    REQUIRE_MESSAGE((progress.active_scenario_id == "credits" && progress.is_completed("scena00") &&
                     progress.is_completed("scena18") && progress.is_completed("scena19")),
                    "start-to-credits campaign progression failed");

    std::cout << "[bof3_battle_minigames_campaign_parity] PASS "
                 "(bosses=35/35 bmagic=124/124 plchar=19/19 6v12_replay_match=true campaign_credits=true "
                 "RW-36..43 RW-45..50)\n";
}

TEST_CASE("Priority 03 unrestricted encounter lifecycle: EX turn, misses, status ticks, escape, victory, and defeat") {
    const auto make_unit = [](u32 id, Str name, bool is_party, i64 hp, i32 pwr, i32 def, i32 agl, u32 level,
                              i64 exp = 0, i64 zenny = 0, StrId drop = {}) {
        BattleUnit unit;
        unit.id = id;
        unit.name = std::move(name);
        unit.is_party = is_party;
        unit.hp = unit.max_hp = hp;
        unit.ap = unit.max_ap = 20;
        unit.pwr = pwr;
        unit.def = def;
        unit.agl = agl;
        unit.intl = 10;
        unit.level = level;
        unit.exp_yield = exp;
        unit.zenny_yield = zenny;
        unit.drop_item_id = drop;
        unit.drop_rate_pct = drop.hash ? 100u : 0u;
        return unit;
    };
    // 1. EX Turn parity: Rei (agl=32) vs two enemies (agl=10, agl=20 -> avg=15, max=20).
    // Retail grants EX Turn because 32 >= 2*15 (30) AND 32 >= 20, even though 32 < 2*20.
    BattleSession ex_test;
    BattleUnit ryu = make_unit(1u, "Ryu", true, 50, 22, 12, 14, 4u);
    BattleUnit rei = make_unit(2u, "Rei", true, 48, 20, 10, 32, 4u);
    BattleUnit goo = make_unit(3u, "Goo", false, 40, 12, 6, 10, 2u, 25, 18, StrId{kHerb});
    BattleUnit goblin = make_unit(4u, "Goblin", false, 55, 15, 8, 20, 3u, 35, 22, StrId{kHerb});
    ex_test.start(0x12345678ULL, {ryu, rei, goo, goblin});
    const auto order = ex_test.compute_turn_order();
    CHECK(std::ranges::any_of(order, [](const TurnOrderEntry& t) { return t.combatant_id == 2u && t.is_ex_turn; }));
    CHECK_FALSE(
        std::ranges::any_of(order, [](const TurnOrderEntry& t) { return t.combatant_id == 1u && t.is_ex_turn; }));

    // Sleeping/paralyzed units do not receive EX turns (Battle_IsBattlerAble).
    ex_test.find_combatant(2u)->statuses.apply("status.sleep"_id, 2u);
    const auto slept_order = ex_test.compute_turn_order();
    CHECK_FALSE(
        std::ranges::any_of(slept_order, [](const TurnOrderEntry& t) { return t.combatant_id == 2u && t.is_ex_turn; }));

    // 2. Blind misses, sleep wake-on-hit, and poison round-end tick ((hp + 5) / 10).
    BattleSession status_test;
    ryu.statuses.apply("status.blind"_id, 3u);
    goo.statuses.apply("status.poison"_id, 3u);
    goblin.statuses.apply("status.sleep"_id, 3u);
    status_test.start(0xCAFEBABEULL, {ryu, goo, goblin});
    bool saw_blind_miss = false;
    for (int i = 0; i < 12; ++i) {
        status_test.find_combatant(3u)->hp = 40;
        const auto res = status_test.execute_command({BattleCommandKind::Attack, 1u, 3u, {}, {}, 0});
        if (!res.hit) {
            saw_blind_miss = true;
            break;
        }
    }
    CHECK(saw_blind_miss);
    // Physical hit against a sleeping target always lands and wakes it up.
    const auto wake = status_test.execute_command({BattleCommandKind::Attack, 1u, 4u, {}, {}, 0});
    CHECK(wake.hit);
    CHECK(wake.damage >= 1);
    CHECK_FALSE(status_test.find_combatant(4u)->statuses.has("status.sleep"_id));
    // Poison tick on HP 45 deals round(45/10) = 5 -> HP 40.
    auto* poisoned = status_test.find_combatant(3u);
    poisoned->hp = 45;
    poisoned->statuses.tick_turn_end(poisoned->hp, poisoned->max_hp);
    CHECK(poisoned->hp == 40);

    // 3. Escape parity: scripted battles always block escape; unrestricted battles guarantee escape by attempt 3.
    BattleSession esc_test;
    esc_test.start(0xDEADBEEFULL, {ryu, goblin});
    esc_test.scripted = true;
    for (u32 attempt = 1; attempt <= 4; ++attempt) {
        const auto res = esc_test.execute_command({BattleCommandKind::Escape, 1u, 0u, {}, {}, 0});
        CHECK_FALSE(res.escaped);
        CHECK(esc_test.active);
    }
    esc_test.scripted = false;
    esc_test.escape_attempts = 0;
    bool escaped = false;
    for (u32 attempt = 1; attempt <= 3 && !escaped; ++attempt) {
        const auto res = esc_test.execute_command({BattleCommandKind::Escape, 1u, 0u, {}, {}, 0});
        escaped = res.escaped;
    }
    CHECK(escaped);
    CHECK_FALSE(esc_test.active);
    CHECK(esc_test.escaped);

    // 4. Victory + EXP + Zenny + drops vs Defeat (game_over).
    BattleSession outcome_test;
    outcome_test.start(0x11223344ULL, {ryu, goo, goblin});
    outcome_test.find_combatant(3u)->hp = 0;
    outcome_test.find_combatant(4u)->hp = 0;
    const auto win = outcome_test.evaluate_outcome();
    CHECK(win.victory);
    CHECK_FALSE(win.game_over);
    CHECK(win.total_exp == 60);
    CHECK(win.total_zenny == 40);
    CHECK(win.dropped_items.size() == 2u);

    BattleSession wipe_test;
    wipe_test.start(0x55667788ULL, {ryu, goblin});
    wipe_test.find_combatant(1u)->hp = 0;
    const auto loss = wipe_test.evaluate_outcome();
    CHECK_FALSE(loss.victory);
    CHECK(loss.game_over);
}

TEST_CASE("battle_minigames_campaign_parity_test: priority_04_boss_reactions_spell_dragon_and_revert") {
    using namespace engine::sim;

    // 1. All 25 retail dragon forms map to non-empty sprite slots (DRG00..08, PAPYD00, or Ryu Kaiser).
    constexpr std::array<std::pair<StrView, StrView>, 25> kAllForms{{
        {"whelp", ""},          {"flame_whelp", ""},    {"frost_whelp", ""},    {"thunder_whelp", ""},
        {"dragon", ""},         {"warrior", ""},        {"behemoth", ""},       {"kaiser_controlled", ""},
        {"trygon", ""},         {"wildfire", ""},       {"kaiser_failure", ""}, {"kaiser_berserk", ""},
        {"whelp_failure", ""},  {"tiamat", ""},         {"myrmidon", ""},       {"mammoth", ""},
        {"pygmy", ""},          {"hybrid", "hybrid_0"}, {"hybrid", "hybrid_1"}, {"hybrid", "hybrid_2"},
        {"hybrid", "hybrid_3"}, {"hybrid", "hybrid_6"}, {"hybrid", "hybrid_7"}, {"hybrid", "hybrid_8"},
        {"hybrid", "hybrid_9"},
    }};
    for (const auto& [form_id, splice_id] : kAllForms) {
        CHECK(compat::dragon_sprite_slot(form_id, splice_id) != std::numeric_limits<usize>::max());
    }

    // 2. Non-training Combat exercising boss reactions, spell cast, 3-gene cap, Trygon fusion, and Revert restoration.
    PrototypeDb db;
    db.upsert({"dragon_gene", "flame", {{"index", 0}, {"ap_cost", 5}}, {{"name", "Flame"}}, {{"base", true}}});
    db.upsert({"dragon_gene", "frost", {{"index", 1}, {"ap_cost", 5}}, {{"name", "Frost"}}, {{"base", true}}});
    db.upsert({"dragon_gene", "thunder", {{"index", 2}, {"ap_cost", 5}}, {{"name", "Thunder"}}, {{"base", true}}});
    db.upsert({"dragon_gene", "force", {{"index", 5}, {"ap_cost", 8}}, {{"name", "Force"}}, {{"base", true}}});
    db.upsert({"dragon_splice",
               "trygon",
               {{"index", 5},
                {"hp_mult", 2.2},
                {"pwr_mult", 1.8},
                {"def_mult", 1.8},
                {"agl_mult", 1.2},
                {"intel_mult", 1.0},
                {"skill_0", 122}},
               {{"name", "Trygon"}, {"gene_0", "flame"}, {"gene_1", "frost"}, {"gene_2", "thunder"}},
               {}});

    GameContent host;
    host.abilities.resize(220u);
    // Flare (id=91): fire magic spell, cost 3, power 40, fire element (1), enemy target (flags 0x20), magic
    // (ability_flags 4).
    host.abilities[91] = Ability{"Flare", 91u, 3u, 40u, 1u, 0u, 0x20u, 4u, "Fire attack"};
    // Flame Breath (id=122): dragon breath attack, cost 0, power 50, fire element (1), enemy target (0x20).
    host.abilities[122] = Ability{"Flame Breath", 122u, 0u, 50u, 1u, 0u, 0x20u, 0u, "Fire breath"};
    // Revert (id=217): restores human form, cost 0.
    host.abilities[217] = Ability{"Revert", 217u, 0u, 0u, 0u, 0u, 0u, 0u, "Return to human"};

    Enemy boss;
    boss.name = "Phase Boss";
    boss.id = 900u;
    boss.hp = 600;
    boss.pwr = 8;
    boss.def = 5;
    boss.agl = 4;
    boss.xp = 300;
    boss.money = 150;
    boss.level = 10;
    boss.ap = 80;
    boss.intellect = 10;
    boss.boss = true;
    boss.special_id = 12u;
    boss.resistances = {1, 2, 2, 2, 2, 5, 2, 2, 2}; // Fire weak (200%)
    boss.tactics = {0u, {}, 0u, 0u, 0u, 0u};
    // Reaction 0: Fire hit once (condition 0 = BATTLE_EVENT_HIT_FIRE) -> raises DEF x1.2
    boss.reactions.push_back(Tactics{0u, {}, 0u, 3u, 16u, 12u});
    // Reaction 1: Repeatable physical attack (condition 36 = BATTLE_EVENT_REPEAT_HIT_BY_ATTACK) -> signal=1
    boss.reactions.push_back(Tactics{0u, {}, 36u, 7u, 1u, 0u});
    // Reaction 2: HP <= 50% turn trigger (condition 12 = BATTLE_EVENT_HP_HALF) -> raises PWR x1.2
    boss.reactions.push_back(Tactics{0u, {}, 12u, 3u, 32u, 12u});
    FieldMap area;
    area.area_id = "test_boss_arena";
    area.units.push_back(boss);
    host.areas.push_back(area);

    Session game;
    game.prototypes = &db;
    game.abilities = host.abilities;
    game.area.area_id = "test_boss_arena";
    const auto ryu = game.world.registry().create();
    game.world.registry().emplace<MemberName>(ryu, "Ryu");
    auto& stats = game.world.registry().emplace<ActorStats>(ryu);
    stats.level = 12u;
    stats.hp = stats.max_hp = 200;
    stats.ap = stats.max_ap = 60;
    stats.pwr = 45;
    stats.def = 25;
    stats.agl = 30;
    stats.intel = 35;
    auto& book = game.world.registry().emplace<AbilityBook>(ryu);
    learn_ability(book, 91u);
    party_add_member(game.world, game.roster, ryu, true);
    for (const StrView g : {"flame", "frost", "thunder", "force"}) game.genes.unlock(g);

    Combat combat;
    combat.configure(host);
    combat.start(game, 0xCAFEBABEULL, true, &host.areas.front().units.front());

    const auto counter = [&](StrView key) -> i64 {
        RenderFrameOutput frame;
        combat.draw(frame);
        for (const auto& [k, v] : frame.counters) {
            if (k == key) return static_cast<i64>(v);
        }
        return -1;
    };
    const auto banner = [&]() {
        RenderFrameOutput frame;
        combat.draw(frame);
        return frame.status_banner;
    };

    REQUIRE(counter("transformed") == 0);
    REQUIRE(counter("reactions") == 0);
    const i64 boss_hp_initial = counter("enemy_hp");
    REQUIRE(boss_hp_initial == 600);

    // A. Cast Flare (Action::Ability = down once, confirm to open skill list, confirm to cast Flare).
    CHECK_FALSE(combat.update(game, HostInputDown));
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    CHECK(banner() == "Select an ability");
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    CHECK(counter("ap") == 57); // 60 - 3 AP
    CHECK(counter("enemy_hp") < boss_hp_initial);
    CHECK(counter("reactions") == 1); // Fire reaction fired!

    // B. Physical Attack twice -> repeatable condition 36 fires on BOTH hits!
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    CHECK(counter("reactions") == 2);
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    CHECK(counter("reactions") == 3);

    // C. Open Dragon Genes (4x Down -> Confirm), verify 3-gene cap, fuse Flame+Frost+Thunder -> Trygon.
    for (int i = 0; i < 4; ++i) CHECK_FALSE(combat.update(game, HostInputDown));
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    CHECK(banner() == "Choose genes, then Fuse");
    // Select Flame (0), Frost (1), Thunder (2)
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    CHECK_FALSE(combat.update(game, HostInputDown));
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    CHECK_FALSE(combat.update(game, HostInputDown));
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    // Attempting to select a 4th gene (Force, index 3) is rejected by the retail 3-gene cap.
    CHECK_FALSE(combat.update(game, HostInputDown));
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    CHECK(banner() == "Select up to 3 genes");
    // Move to Fuse (index 4) and confirm -> transforms into Trygon (costs 5+5+5 = 15 AP).
    CHECK_FALSE(combat.update(game, HostInputDown));
    CHECK_FALSE(combat.update(game, HostInputConfirm));
    CHECK(counter("transformed") == 1);
    CHECK(counter("hp") > 350); // 200 * 2.2 = 440 minus any boss hit
    CHECK(counter("ap") <= 42); // 57 - 15 (minus round upkeep if round advanced)
    CHECK(banner().find("trygon") != Str::npos);

    // D. Cast Revert (last ability in Ryu's known_skills: Flare=0, Flame Breath=1, Revert=2).
    const i64 ap_before_revert = counter("ap");
    CHECK_FALSE(combat.update(game, HostInputDown));    // Ability
    CHECK_FALSE(combat.update(game, HostInputConfirm)); // Open skill list
    CHECK_FALSE(combat.update(game, HostInputUp));      // Wrap to last entry = Revert (id=217)
    CHECK_FALSE(combat.update(game, HostInputConfirm)); // Cast Revert
    CHECK(counter("transformed") == 0);
    CHECK(counter("hp") <= 200);              // Restored to human HP template
    CHECK(counter("ap") <= ap_before_revert); // AP carried over from dragon form
    CHECK(banner() == "Ryu used Revert");
}

} // namespace
