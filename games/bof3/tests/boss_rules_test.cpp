#include <bof3/systems/battle/boss_rules.hpp>
#include <bof3/assets/schema/types.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3;

TEST_CASE("BossRules parameterizes Dauna Mine enemies and 15 simple boss overlays and leaves unmigrated custom bosses "
          "untouched") {
    for (bof3::u32 ai_id : {3u,  6u,  7u,  15u, 16u, 18u, 19u, 20u, 27u, 28u, 29u, 34u, 35u,
                            36u, 37u, 38u, 44u, 45u, 47u, 49u, 51u, 52u, 53u, 55u, 56u, 60u}) {
        const auto spec = BossRules::EnemySpec(ai_id);
        CHECK(spec.parameterized);
        if (spec.init_kind != BossEnemyInitKind::UnusedStub) {
            CHECK(spec.scripts.size() >= 12u);
            CHECK(spec.sound_ids.size() >= 4u);
        }
    }
    // Verify exact untrimmed spans on multi-slot tables (boss014 8-word, boss017 36-byte/12-word).
    CHECK(BossRules::EnemySpec(15u).sound_ids.size() == 8u);
    CHECK(BossRules::EnemySpec(18u).scripts.size() == 36u);
    CHECK(BossRules::EnemySpec(18u).sound_ids.size() == 12u);
    CHECK(BossRules::EnemySpec(18u).sound_ids[4] == 0xFFFFu);
    CHECK(BossRules::EnemySpec(18u).sound_ids[11] == 0xFFFFu);
    CHECK(BossRules::EnemySpec(53u).sound_ids.size() == 4u);

    // Custom .bss bosses, boss050 (custom attack effect), and out-of-range IDs stay native.
    for (bof3::u32 custom_ai : {0u, 1u, 2u, 4u, 5u, 8u, 13u, 14u, 21u, 25u, 33u, 40u, 41u, 57u, 58u, 62u, 10000u}) {
        CHECK_FALSE(BossRules::EnemySpec(custom_ai).parameterized);
    }

    // All 20 scripted encounters belonging to the 15 retired simple bosses are parameterized.
    for (bof3::u32 enc :
         {14u, 15u, 17u, 22u, 23u, 24u, 29u, 30u, 31u, 32u, 37u, 38u, 40u, 42u, 44u, 45u, 46u, 48u, 49u, 53u}) {
        CHECK(BossRules::EncounterSpec(enc).parameterized_hooks);
    }

    // Random 0, Dauna Mine (1, 4..7), .bss bosses (16, 25..27, 34, 35), boss050 (50), and out-of-range IDs stay native.
    for (bof3::u32 custom_enc : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 16u, 25u, 26u, 27u, 34u, 35u, 50u, 55u, 9999u}) {
        CHECK_FALSE(BossRules::EncounterSpec(custom_enc).parameterized_hooks);
    }
}

TEST_CASE("Gary waits for Mogu's countdown while the other miners count individually") {
    const auto start = BossRules::EvaluateMineCollapse(7, 1, 0, 0, 0);
    REQUIRE(start.timer == 60);
    auto timer = start.timer;
    for (bof3::u32 frame = 1; frame <= 60; ++frame) {
        const auto gary = BossRules::EvaluateMineCollapse(6, 1, 1, timer, 1);
        CHECK(gary.phase == MineCollapsePhase::Wait);
        CHECK(gary.timer == timer);
        const auto mogu = BossRules::EvaluateMineCollapse(7, 1, 1, timer, 1);
        timer = mogu.timer;
        CHECK(mogu.phase == (frame == 60 ? MineCollapsePhase::Drop : MineCollapsePhase::Wait));
    }
    CHECK(BossRules::EvaluateMineCollapse(6, 1, 1, timer, 2).phase == MineCollapsePhase::Drop);
    CHECK(BossRules::EvaluateMineCollapse(3, 5, 1, timer, 2).phase == MineCollapsePhase::Wait);
    CHECK(BossRules::EvaluateMineCollapse(3, 5, 1, 60, 1).phase == MineCollapsePhase::Drop);
}

TEST_CASE("BossRules handles specialized simple boss variants, endings, and end-battle hooks") {
    // Contest Garr (AI 27 / Enc 22).
    const auto garr = BossRules::EnemySpec(27u);
    CHECK(garr.init_kind == BossEnemyInitKind::ContestGarr);
    CHECK(garr.defeat_kind == BossEnemyDefeatKind::EndDefeat);
    CHECK(garr.has_entrance_step);
    const auto garr_end = BossRules::EvaluateEnding(22u, 0u, 0u);
    CHECK(garr_end.exit == BossEndingExit::ToArea);
    CHECK(garr_end.set_script_var0);
    CHECK(garr_end.script_var0 == 0x0Cu);
    CHECK(garr_end.set_party_order);
    CHECK(garr_end.party_order == 3u);
    CHECK(garr_end.set_bgm);
    CHECK(garr_end.bgm_before_exit);
    CHECK(garr_end.bgm_id == 0x6Au);
    CHECK(garr_end.set_no_bgm);
    CHECK(garr_end.clear_keep_bgm);
    const auto garr_post = BossRules::EvaluateEndBattle(22u);
    CHECK(garr_post.show_actor_mask == 1u);
    CHECK(garr_post.select_actor0_script);
    CHECK(garr_post.set_scene_record);
    CHECK(garr_post.scene_record == 0xAAu);
    CHECK(garr_post.script_id == 6u);
    CHECK(garr_post.set_mirror);
    CHECK_FALSE(garr_post.mirror_value);
    CHECK(garr_post.clear_scale);

    // Boss023 Bully selects script/sound table by actor.vars[2].
    CHECK(BossRules::EnemySpec(28u, 3u).sound_ids[0] == 0x0600u);
    CHECK(BossRules::EnemySpec(28u, 3u).scripts[0] == 0x82u);
    CHECK(BossRules::EnemySpec(28u, 4u).sound_ids[0] == 0x0601u);
    CHECK(BossRules::EnemySpec(28u, 4u).scripts[0] == 0x81u);
    CHECK(BossRules::EnemySpec(28u, 0u).sound_ids[0] == 0x0602u);

    // Boss037 Elder uses own_mode = true (Boss_StartEnemyScriptAction).
    CHECK(BossRules::EnemySpec(44u).own_mode);

    // Boss030 Gisshan increments script_var0 on victory and sets BGM after exit.
    const auto gisshan_win = BossRules::EvaluateEnding(30u, BossRules::kBattleResultVictory, 7u);
    CHECK(gisshan_win.exit == BossEndingExit::Victory);
    CHECK(gisshan_win.set_script_var0);
    CHECK(gisshan_win.script_var0 == 8u);
    CHECK(gisshan_win.sub_step == 0x0Cu);
    CHECK(gisshan_win.set_bgm);
    CHECK_FALSE(gisshan_win.bgm_before_exit);
    CHECK(gisshan_win.bgm_id == 0x5Au);

    // Boss031 clears KEEP_BGM on defeat and sets g_CurrentActor + mirror=1 on end_battle.
    CHECK(BossRules::EvaluateEnding(31u, 0u, 0u).clear_keep_bgm);
    const auto b31_post = BossRules::EvaluateEndBattle(31u);
    CHECK(b31_post.set_current_actor);
    CHECK(b31_post.set_mirror);
    CHECK(b31_post.mirror_value);
    CHECK(b31_post.script_id == 1u);

    // Boss032 sends party to ending pose and sets result bit 8.
    const auto b32_win = BossRules::EvaluateEnding(32u, BossRules::kBattleResultVictory, 0u);
    CHECK(b32_win.send_party_pose);
    CHECK(b32_win.set_result_bit8);
    CHECK(b32_win.bgm_before_exit);

    // Boss038 Ammonite centers camera on enemy 7; Boss040 Huge Slug (53) vs Boss049 Manmo (49).
    CHECK(BossRules::EnemySpec(45u).init_kind == BossEnemyInitKind::Ammonite);
    CHECK(BossRules::EncounterSpec(38u).center_camera_on_enemy7);
    CHECK(BossRules::EvaluateEnding(49u, BossRules::kBattleResultVictory, 0u).sub_step == 10u);
    CHECK(BossRules::EvaluateEnding(53u, BossRules::kBattleResultVictory, 0u).sub_step == 38u);
}

} // namespace
