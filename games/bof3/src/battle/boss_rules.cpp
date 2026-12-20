#include <bof3/boss_rules.hpp>

#include <array>

namespace bof3 {

namespace {

constexpr std::uint16_t kSndNone = 0xFFFF;
constexpr std::uint8_t kMirrorBit = 0x80;

enum class FacingMirror : std::uint8_t {
    Same,
    MirrorFirst,
    MirrorSecond,
};

consteval std::array<std::uint8_t, 12> make_facing_scripts(FacingMirror mode, std::uint8_t s0, std::uint8_t s1,
                                                           std::uint8_t s2, std::uint8_t s3, std::uint8_t s4) noexcept {
    const auto pair = [mode](std::uint8_t s) -> std::array<std::uint8_t, 2> {
        switch (mode) {
        case FacingMirror::Same:
            return {s, s};
        case FacingMirror::MirrorFirst:
            return {static_cast<std::uint8_t>(s | kMirrorBit), s};
        case FacingMirror::MirrorSecond:
            return {s, static_cast<std::uint8_t>(s | kMirrorBit)};
        }
        return {s, s};
    };
    const auto p0 = pair(s0);
    const auto p1 = pair(s1);
    const auto p2 = pair(s2);
    const auto p3 = pair(s3);
    const auto p4 = pair(s4);
    return {p0[0], p0[1], p1[0], p1[1], p2[0], p2[1], p3[0], p3[1], p4[0], p4[1], 0x00, 0x00};
}

constexpr unsigned kMineCrew = 3;
constexpr unsigned kGary = 6;
constexpr unsigned kMogu = 7;
constexpr auto kMineCrewScripts = std::to_array<std::uint8_t>({0, 129, 2, 131, 4, 133, 2, 131, 0, 129, 0, 0});
constexpr auto kGaryScripts = make_facing_scripts(FacingMirror::MirrorSecond, 25, 26, 27, 26, 25);
constexpr auto kMoguScripts = make_facing_scripts(FacingMirror::MirrorSecond, 20, 21, 22, 21, 20);
constexpr auto kCharredScripts = make_facing_scripts(FacingMirror::MirrorSecond, 1, 1, 1, 1, 1);
constexpr auto kMoguCharredScripts = make_facing_scripts(FacingMirror::MirrorSecond, 0, 0, 0, 0, 0);

constexpr auto kScriptsBoss014 = make_facing_scripts(FacingMirror::MirrorSecond, 2, 3, 4, 3, 2);
constexpr auto kScriptsBoss015 = make_facing_scripts(FacingMirror::Same, 0, 1, 2, 1, 0);
// boss017 carries 36 script bytes (12 active + 24 companion slots) and 12 sound entries.
constexpr std::array<std::uint8_t, 36> kScriptsBoss017{
    0x81, 0x01, 0x82, 0x02, 0x83, 0x03, 0x84, 0x04, 0x81, 0x01, 0x00, 0x00, 0x81, 0x01, 0x82, 0x02, 0x83, 0x03,
    0x82, 0x02, 0x81, 0x01, 0x00, 0x00, 0x81, 0x01, 0x82, 0x02, 0x83, 0x03, 0x82, 0x02, 0x81, 0x01, 0x00, 0x00,
};
constexpr auto kScriptsBoss022 = make_facing_scripts(FacingMirror::MirrorSecond, 1, 2, 3, 2, 1);
constexpr auto kScriptsBoss023Default = make_facing_scripts(FacingMirror::MirrorFirst, 1, 2, 3, 2, 1);
constexpr auto kScriptsBoss023Var3 = make_facing_scripts(FacingMirror::MirrorFirst, 2, 3, 4, 3, 2);
constexpr auto kScriptsBoss024 = make_facing_scripts(FacingMirror::MirrorFirst, 0, 2, 3, 1, 0);
constexpr auto kScriptsBoss029 = make_facing_scripts(FacingMirror::MirrorSecond, 0, 1, 2, 1, 0);
constexpr auto kScriptsBoss030Main = make_facing_scripts(FacingMirror::MirrorSecond, 5, 3, 4, 2, 0);
constexpr auto kScriptsBoss030ScyllaAnd031 = make_facing_scripts(FacingMirror::MirrorFirst, 0, 2, 3, 2, 0);
constexpr auto kScriptsBoss032 = make_facing_scripts(FacingMirror::MirrorSecond, 0, 2, 4, 1, 0);
constexpr auto kScriptsBoss037 = make_facing_scripts(FacingMirror::Same, 0, 2, 3, 1, 0);
constexpr auto kScriptsBoss038 = make_facing_scripts(FacingMirror::Same, 0, 1, 2, 3, 0);
constexpr auto kScriptsBoss040 = make_facing_scripts(FacingMirror::Same, 1, 2, 4, 3, 1);
constexpr auto kScriptsBoss042 = make_facing_scripts(FacingMirror::MirrorSecond, 0, 1, 4, 1, 0);
constexpr auto kScriptsBoss049 = make_facing_scripts(FacingMirror::Same, 0, 2, 4, 6, 0);

constexpr std::array<std::uint16_t, 4> kSnd600Only{0x0600, kSndNone, kSndNone, kSndNone};
constexpr std::array<std::uint16_t, 12> kSndBoss017{
    0x0600,   kSndNone, kSndNone, kSndNone, kSndNone, kSndNone,
    kSndNone, kSndNone, kSndNone, kSndNone, kSndNone, kSndNone,
};
constexpr std::array<std::uint16_t, 4> kSnd601Only{0x0601, kSndNone, kSndNone, kSndNone};
constexpr std::array<std::uint16_t, 4> kSnd602Only{0x0602, kSndNone, kSndNone, kSndNone};
constexpr std::array<std::uint16_t, 4> kSndAllNone{kSndNone, kSndNone, kSndNone, kSndNone};
constexpr std::array<std::uint16_t, 8> kSndBoss014{0x0600, 0x0600, kSndNone, 0x0601,
                                                   0x0600, 0x0600, kSndNone, kSndNone};
constexpr std::array<std::uint16_t, 4> kSnd600x2{0x0600, 0x0600, kSndNone, kSndNone};
constexpr std::array<std::uint16_t, 4> kSnd600And601Tail{0x0600, kSndNone, kSndNone, 0x0601};
constexpr std::array<std::uint16_t, 4> kSnd600And601Mid{0x0600, kSndNone, 0x0601, kSndNone};
constexpr std::array<std::uint16_t, 4> kSnd600_601_602{0x0600, 0x0601, 0x0602, kSndNone};
constexpr std::array<std::uint16_t, 4> kSnd600_601_602x2{0x0600, 0x0601, 0x0602, 0x0602};
constexpr std::array<std::uint16_t, 4> kSnd601_600_602{0x0601, 0x0600, 0x0602, kSndNone};
constexpr std::array<std::uint16_t, 4> kSnd600_602_601{0x0600, 0x0602, 0x0601, kSndNone};
constexpr std::array<std::uint16_t, 4> kSnd600x2_601{0x0600, 0x0600, 0x0601, kSndNone};

constexpr BossEnemySpec make_enemy(std::span<const std::uint8_t> scripts, std::span<const std::uint16_t> sounds,
                                   bool own_mode, BossEnemyInitKind init_kind = BossEnemyInitKind::Standard,
                                   BossEnemyDefeatKind defeat_kind = BossEnemyDefeatKind::Standard,
                                   bool has_entrance = false) noexcept {
    return {true, init_kind, defeat_kind, has_entrance, own_mode, scripts, sounds};
}

constexpr BossEncounterSpec make_sample_enc() noexcept {
    BossEncounterSpec s{};
    s.parameterized_hooks = true;
    s.ending_kind = BossEndingKind::StandardVictory;
    s.end_battle_kind = BossEndBattleKind::None;
    s.set_sub_step = true;
    s.victory_sub_step = 5;
    return s;
}

} // namespace

MineCollapse BossRules::mine_collapse(unsigned ai_id, unsigned encounter_id, std::uint8_t step,
                                      std::uint16_t shared_timer, std::uint8_t actor_timer) noexcept {
    if (ai_id != kMineCrew && ai_id != kGary && ai_id != kMogu) {
        return {};
    }
    MineCollapse result;
    if (ai_id == kMineCrew) {
        result.actor = MineCollapseActor::MineCrew;
    } else if (ai_id == kMogu) {
        result.actor = MineCollapseActor::Mogu;
    }
    if (step == 0) {
        result.phase = MineCollapsePhase::Start;
        result.timer = ai_id == kGary ? shared_timer : 60;
        return result;
    }
    if (step != 1) {
        result.phase = MineCollapsePhase::Animate;
        return result;
    }

    // Gary waits for Mogu to finish counting down the shared battle timer.
    result.timer = shared_timer;
    if (ai_id == kMogu) {
        --result.timer;
    } else if (ai_id == kMineCrew) {
        result.timer = static_cast<std::uint8_t>(actor_timer - 1);
    }
    if (result.timer != 0) {
        result.phase = MineCollapsePhase::Wait;
        return result;
    }

    constexpr unsigned engineer_foreman = 5;
    result.phase = MineCollapsePhase::Drop;
    result.mirror = ai_id == kMineCrew && encounter_id != engineer_foreman;
    result.script_id = ai_id == kMogu ? 0 : 1;
    result.scripts = ai_id == kMogu ? kMoguCharredScripts : kCharredScripts;
    return result;
}

BossEnemySpec BossRules::enemy_spec(unsigned ai_id, std::uint8_t var2) noexcept {
    switch (ai_id) {
    case kMineCrew:
        return make_enemy(kMineCrewScripts, kSnd600Only, false, BossEnemyInitKind::Standard,
                          BossEnemyDefeatKind::EndDefeat);
    case kGary:
        return make_enemy(kGaryScripts, kSnd600Only, false, BossEnemyInitKind::Standard,
                          BossEnemyDefeatKind::EndDefeat);
    case kMogu:
        return make_enemy(kMoguScripts, kSnd601Only, false, BossEnemyInitKind::Standard,
                          BossEnemyDefeatKind::EndDefeat);
    case 15: // boss014 Rocky
        return make_enemy(kScriptsBoss014, kSndBoss014, false);
    case 16: // boss015 Pooch
        return make_enemy(kScriptsBoss015, kSnd600And601Tail, false);
    case 18: // boss017 Mutant
        return make_enemy(kScriptsBoss017, kSndBoss017, false, BossEnemyInitKind::Standard,
                          BossEnemyDefeatKind::EndDefeat);
    case 19: // boss017 unused stub 0
    case 20: // boss017 unused stub 1
        return {true, BossEnemyInitKind::UnusedStub, BossEnemyDefeatKind::Standard, false, false, {}, {}};
    case 27: // boss022 Contest Garr
        return make_enemy(kScriptsBoss022, kSnd600_601_602, false, BossEnemyInitKind::ContestGarr,
                          BossEnemyDefeatKind::EndDefeat, true);
    case 28: // boss023 Bully (selects script/sound variant from actor.vars[2])
        if (var2 == 3) {
            return make_enemy(kScriptsBoss023Var3, kSnd600Only, false, BossEnemyInitKind::Boss023Variant);
        }
        if (var2 == 4) {
            return make_enemy(kScriptsBoss023Default, kSnd601Only, false, BossEnemyInitKind::Boss023Variant);
        }
        return make_enemy(kScriptsBoss023Default, kSnd602Only, false, BossEnemyInitKind::Boss023Variant);
    case 29: // boss024 Stallion
        return make_enemy(kScriptsBoss024, kSnd600And601Tail, false);
    case 34: // boss029 Dolphin
        return make_enemy(kScriptsBoss029, kSnd600x2, false);
    case 35: // boss030 Gisshan
        return make_enemy(kScriptsBoss030Main, kSndAllNone, false);
    case 36: // boss030 Scylla/Charybdis
        return make_enemy(kScriptsBoss030ScyllaAnd031, kSnd600Only, false);
    case 37: // boss031 Garr Angel Tower
        return make_enemy(kScriptsBoss030ScyllaAnd031, kSnd600_601_602x2, false, BossEnemyInitKind::Standard,
                          BossEnemyDefeatKind::RequestScript1Mirror);
    case 38: // boss032 Dragon Zombie
        return make_enemy(kScriptsBoss032, kSnd600Only, true, BossEnemyInitKind::Standard,
                          BossEnemyDefeatKind::RequestScript0);
    case 44: // boss037 Elder
        return make_enemy(kScriptsBoss037, kSnd601_600_602, true);
    case 45: // boss038 Black Ship Ammonite
        return make_enemy(kScriptsBoss038, kSnd600_602_601, true, BossEnemyInitKind::Ammonite);
    case 47: // boss040 Sample 2
    case 60: // boss040 Huge Slug
        return make_enemy(kScriptsBoss040, kSnd600Only, true);
    case 49: // boss042 Sample 4
        return make_enemy(kScriptsBoss042, kSnd600x2_601, true);
    case 51: // boss038 Sample 6
        return make_enemy(kScriptsBoss038, kSnd600_602_601, true);
    case 52: // boss049 Sample 7
    case 56: // boss049 Manmo
        return make_enemy(kScriptsBoss049, kSnd600And601Mid, true);
    case 53: // boss014 Sample 8 (BOSS046 copy; slices &g_BossEnemyActions[4])
        return make_enemy(kScriptsBoss014, std::span{kSndBoss014}.subspan(4), true);
    case 55: // boss024 Sample 10
        return make_enemy(kScriptsBoss024, kSnd600And601Tail, true);
    default:
        return {};
    }
}

BossEncounterSpec BossRules::encounter_spec(unsigned encounter_id) noexcept {
    BossEncounterSpec s{};
    switch (encounter_id) {
    case 14: // boss014 Rocky
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_script_var0 = true;
        s.victory_script_var0 = 0x0C;
        s.end_battle_kind = BossEndBattleKind::ClearActors;
        s.actor_mask = 1U << 0;
        return s;
    case 15: // boss015 Pooch
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_script_var0 = true;
        s.victory_script_var0 = 0x4B;
        s.end_battle_kind = BossEndBattleKind::ClearActors;
        s.actor_mask = 1U << 1;
        return s;
    case 17: // boss017 Mutant
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_script_var0 = true;
        s.victory_script_var0 = 0x14;
        s.end_battle_kind = BossEndBattleKind::ShowActors;
        s.actor_mask = 1U << 0;
        return s;
    case 22: // boss022 Contest Garr
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::ContestGarrAlwaysArea;
        s.set_script_var0 = true;
        s.victory_script_var0 = 0x0C;
        s.set_bgm = true;
        s.bgm_before_exit = true;
        s.victory_bgm_id = 0x6A;
        s.set_no_bgm = true;
        s.end_battle_kind = BossEndBattleKind::ShowAndSelectScript;
        s.actor_mask = 1U << 0;
        s.end_set_scene_record = true;
        s.end_scene_record = 0xAA;
        s.end_set_mirror = true;
        s.end_mirror_value = false;
        s.end_clear_scale = true;
        s.end_script_id = 6;
        return s;
    case 23: // boss023 Bully
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_script_var0 = true;
        s.victory_script_var0 = 0x0A;
        s.end_battle_kind = BossEndBattleKind::ClearActors;
        s.actor_mask = (1U << 0) | (1U << 1) | (1U << 2);
        return s;
    case 24: // boss024 Stallion
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_script_var0 = true;
        s.victory_script_var0 = 5;
        s.set_no_bgm = true;
        s.set_bgm = true;
        s.bgm_before_exit = true;
        s.victory_bgm_id = 0x44;
        s.end_battle_kind = BossEndBattleKind::ClearActors;
        s.actor_mask = 1U << 3;
        return s;
    case 29: // boss029 Dolphin
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_sub_step = true;
        s.victory_sub_step = 0x1C;
        s.set_bgm = true;
        s.victory_bgm_id = 0x62;
        s.end_battle_kind = BossEndBattleKind::ClearActors;
        s.actor_mask = 1U << 0;
        return s;
    case 30: // boss030 Gisshan
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.inc_script_var0 = true;
        s.set_sub_step = true;
        s.victory_sub_step = 0x0C;
        s.set_bgm = true;
        s.victory_bgm_id = 0x5A;
        s.end_battle_kind = BossEndBattleKind::ClearActors;
        s.actor_mask = (1U << 0) | (1U << 1) | (1U << 2);
        return s;
    case 31: // boss031 Garr Angel Tower
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_sub_step = true;
        s.victory_sub_step = 0x14;
        s.clear_keep_bgm_on_defeat = true;
        s.end_battle_kind = BossEndBattleKind::ShowAndSelectScript;
        s.actor_mask = 1U << 0;
        s.end_set_current_actor = true;
        s.end_script_id = 1;
        s.end_set_mirror = true;
        s.end_mirror_value = true;
        return s;
    case 32: // boss032 Dragon Zombie
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.send_party_pose = true;
        s.set_bgm = true;
        s.bgm_before_exit = true;
        s.victory_bgm_id = 0x6B;
        s.set_sub_step = true;
        s.victory_sub_step = 0x0E;
        s.set_result_bit8 = true;
        s.end_battle_kind = BossEndBattleKind::ShowAndSelectScript;
        s.actor_mask = 1U << 0;
        s.end_set_current_actor = true;
        s.end_script_id = 0;
        return s;
    case 37: // boss037 Elder
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_sub_step = true;
        s.victory_sub_step = 28;
        s.end_battle_kind = BossEndBattleKind::None;
        return s;
    case 38: // boss038 Ammonite
        s.parameterized_hooks = true;
        s.center_camera_on_enemy7 = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_script_var0 = true;
        s.victory_script_var0 = 5;
        s.set_sub_step = true;
        s.victory_sub_step = 0x20;
        s.set_bgm = true;
        s.bgm_before_exit = true;
        s.victory_bgm_id = 0x77;
        s.end_battle_kind = BossEndBattleKind::None;
        return s;
    case 40: // boss040 Sample 2
    case 42: // boss042 Sample 4
    case 44: // boss038 Sample 6
    case 45: // boss049 Sample 7
    case 46: // boss014 Sample 8 (BOSS046 copy)
    case 48: // boss024 Sample 10
        return make_sample_enc();
    case 49: // boss049 Manmo
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_sub_step = true;
        s.victory_sub_step = 10;
        s.end_battle_kind = BossEndBattleKind::None;
        return s;
    case 53: // boss040 Huge Slug
        s.parameterized_hooks = true;
        s.ending_kind = BossEndingKind::StandardVictory;
        s.set_sub_step = true;
        s.victory_sub_step = 38;
        s.end_battle_kind = BossEndBattleKind::None;
        return s;
    default:
        return s;
    }
}

BossEndingDecision BossRules::evaluate_ending(unsigned encounter_id, std::uint8_t result_flags,
                                              std::uint8_t current_script_var0) noexcept {
    const auto spec = encounter_spec(encounter_id);
    BossEndingDecision out{};
    switch (spec.ending_kind) {
    case BossEndingKind::StandardVictory:
        if ((result_flags & kBattleResultVictory) != 0U) {
            out.exit = BossEndingExit::Victory;
            out.send_party_pose = spec.send_party_pose;
            if (spec.set_sub_step) {
                out.set_sub_step = true;
                out.sub_step = spec.victory_sub_step;
            }
            if (spec.set_script_var0) {
                out.set_script_var0 = true;
                out.script_var0 = spec.victory_script_var0;
            } else if (spec.inc_script_var0) {
                out.set_script_var0 = true;
                out.script_var0 = static_cast<std::uint8_t>(current_script_var0 + 1U);
            }
            if (spec.set_bgm) {
                out.set_bgm = true;
                out.bgm_before_exit = spec.bgm_before_exit;
                out.bgm_id = spec.victory_bgm_id;
            }
            out.set_no_bgm = spec.set_no_bgm;
            out.set_result_bit8 = spec.set_result_bit8;
        } else {
            out.exit = BossEndingExit::Defeat;
            out.clear_keep_bgm = spec.clear_keep_bgm_on_defeat;
        }
        return out;

    case BossEndingKind::ContestGarrAlwaysArea:
        out.exit = BossEndingExit::ToArea;
        out.set_script_var0 = true;
        out.script_var0 = spec.victory_script_var0;
        out.set_party_order = true;
        out.party_order = 3;
        out.set_bgm = true;
        out.bgm_before_exit = true;
        out.bgm_id = spec.victory_bgm_id;
        out.set_no_bgm = spec.set_no_bgm;
        out.clear_keep_bgm = true;
        return out;

    case BossEndingKind::None:
        return out;
    }
    return out;
}

BossEndBattleDecision BossRules::evaluate_end_battle(unsigned encounter_id) noexcept {
    const auto spec = encounter_spec(encounter_id);
    BossEndBattleDecision out{};
    switch (spec.end_battle_kind) {
    case BossEndBattleKind::ShowActors:
        out.show_actor_mask = spec.actor_mask;
        return out;
    case BossEndBattleKind::ClearActors:
        out.clear_actor_mask = spec.actor_mask;
        return out;
    case BossEndBattleKind::ShowAndSelectScript:
        out.show_actor_mask = spec.actor_mask;
        out.select_actor0_script = true;
        out.set_scene_record = spec.end_set_scene_record;
        out.scene_record = spec.end_scene_record;
        out.script_id = spec.end_script_id;
        out.set_current_actor = spec.end_set_current_actor;
        out.set_mirror = spec.end_set_mirror;
        out.mirror_value = spec.end_mirror_value;
        out.clear_scale = spec.end_clear_scale;
        return out;
    case BossEndBattleKind::None:
        return out;
    }
    return out;
}

} // namespace bof3
