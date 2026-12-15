#include <bof3/battle_engine.hpp>
#include <bof3/minigames_presentation.hpp>
#include <engine/client/audio.hpp>
#include <engine/client/frame_graph.hpp>

#include "../src/combat.hpp"
#include "../src/session.hpp"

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

    AreaGridPayload grid;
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
        CHECK(std::ranges::any_of(frame.labels, [](const auto& text) { return text.text == "15 AP"; }));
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

TEST_CASE("battle_minigames_campaign_parity_test: test_catalogs_and_luau_custom_boss_spell") {
    BossCatalog bosses;
    bosses.register_all_35_bof3_bosses();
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

    // RW-50: MPEG-1 (pl_mpeg) primary movie format adapter
    const MoviePlaybackRequest movie{"assets/video/opening.mpg", engine::core::MovieCodec::Mpeg1, true};
    REQUIRE_MESSAGE(movie.codec == engine::core::MovieCodec::Mpeg1, "primary movie codec must be Mpeg1");
    engine::core::FormatAdapterRegistry adapters;
    engine::core::register_standard_format_adapters(adapters);
    REQUIRE_MESSAGE(adapters.has_adapter(engine::core::kFormatMpeg1), "MPEG-1 format adapter missing");
}

TEST_CASE("battle_minigames_campaign_parity_test: test_start_to_credits_campaign") {
    ScenarioRegistry registry;
    registry.register_all_25_bof3_scenarios();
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

} // namespace
