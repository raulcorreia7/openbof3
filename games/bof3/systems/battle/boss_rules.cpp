#include <bof3/systems/field/boss_encounter_specs.hpp>
#include <bof3/systems/field/boss_enemy_specs.hpp>

namespace bof3 {
namespace {

constexpr u16 kMineCrewStartTimerFrames = 60;
constexpr u8 kContestGarrPartyOrder = 3;
constexpr f64 kBossPhaseTwoHpThreshold = 0.65;
constexpr f64 kBossEnragedHpThreshold = 0.30;
constexpr u8 kBossPhaseOneTier = 1;
constexpr u8 kBossPhaseTwoTier = 2;
constexpr u8 kBossEnragedTier = 3;
constexpr u8 kBossPriorityPhaseOne = 2;
constexpr u8 kBossPriorityPhaseTwo = 3;
constexpr u8 kBossPriorityEnraged = 4;

} // namespace

MineCollapse BossRules::EvaluateMineCollapse(u32 ai_id, u32 encounter_id, u8 step, u16 shared_timer,
                                             u8 actor_timer) noexcept {
    using namespace detail;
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
        result.timer = ai_id == kGary ? shared_timer : kMineCrewStartTimerFrames;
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
        result.timer = static_cast<u8>(actor_timer - 1);
    }
    if (result.timer != 0) {
        result.phase = MineCollapsePhase::Wait;
        return result;
    }

    constexpr u32 kEngineerForeman = 5;
    result.phase = MineCollapsePhase::Drop;
    result.mirror = ai_id == kMineCrew && encounter_id != kEngineerForeman;
    result.script_id = ai_id == kMogu ? 0 : 1;
    result.scripts = ai_id == kMogu ? kMoguCharredScripts : kCharredScripts;
    return result;
}

BossEnemySpec BossRules::EnemySpec(u32 ai_id, u8 var2) noexcept {
    return detail::LookupEnemySpec(ai_id, var2);
}

BossEncounterSpec BossRules::EncounterSpec(u32 encounter_id) noexcept {
    return detail::LookupEncounterSpec(encounter_id);
}

BossEndingDecision BossRules::EvaluateEnding(u32 encounter_id, u8 result_flags, u8 current_script_var0) noexcept {
    const auto spec = EncounterSpec(encounter_id);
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
                out.script_var0 = static_cast<u8>(current_script_var0 + 1U);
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
        out.party_order = kContestGarrPartyOrder;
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

BossEndBattleDecision BossRules::EvaluateEndBattle(u32 encounter_id) noexcept {
    const auto spec = EncounterSpec(encounter_id);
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

BossPhaseHint BossRules::EvaluatePhaseHint(u32 ai_id, f64 hp_ratio) noexcept {
    const BossEnemySpec spec = EnemySpec(ai_id);
    if (hp_ratio < kBossEnragedHpThreshold) {
        return BossPhaseHint{
            .phase_tier = kBossEnragedTier,
            .ticket_priority_tier = kBossPriorityEnraged,
            .allow_signature = true,
            .escalate_aoe = true,
        };
    }
    if (hp_ratio < kBossPhaseTwoHpThreshold) {
        return BossPhaseHint{
            .phase_tier = kBossPhaseTwoTier,
            .ticket_priority_tier = kBossPriorityPhaseTwo,
            .allow_signature = spec.own_mode || spec.parameterized || ai_id == 0u,
            .escalate_aoe = spec.own_mode,
        };
    }
    return BossPhaseHint{
        .phase_tier = kBossPhaseOneTier,
        .ticket_priority_tier = kBossPriorityPhaseOne,
        .allow_signature = false,
        .escalate_aoe = false,
    };
}

} // namespace bof3
