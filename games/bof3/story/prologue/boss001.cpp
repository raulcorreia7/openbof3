// [bof3:boss.gary_mogu] Source: BOSS001 (emi/boss/boss001/13 :: Boss001_OnBattleEvent, Boss001_StepGaryCollapse,
// Boss001_StepMoguCollapse)
#include "boss001.hpp"

namespace bof3::story::boss {

void GaryMoguBoss::Reset(GaryMoguEncounterState& state) noexcept {
    state = GaryMoguEncounterState{};
    state.gary.active_scripts = kBossGaryScripts;
    state.mogu.active_scripts = kBossMoguScripts;
}

void GaryMoguBoss::OnBattleEvent(GaryMoguEncounterState& state, BossEventMode mode, u8 active_battler, u16 ability_id,
                                 bool reprisal_pending, u8 target_selector) noexcept {
    switch (mode) {
    case BossEventMode::ActionStart:
        if (active_battler == 0u && ability_id == kBoss001AbilityWhelpBreath) {
            state.gary_hp = 1;
            state.gary_max_hp = 1;
            state.mogu_hp = 1;
            state.mogu_max_hp = 1;
            state.ryu_dragon_form = false;
        }
        break;
    case BossEventMode::RestartBegin:
        if (reprisal_pending && target_selector == 0u) {
            state.boss_flags |= 1u;
        }
        break;
    case BossEventMode::RestartEnd:
        if ((state.boss_flags & 1u) != 0u) {
            state.force_whelp_breath = true;
        }
        break;
    case BossEventMode::BattleReset:
        state.ryu_dragon_form = true;
        break;
    case BossEventMode::TurnEnd:
    case BossEventMode::Tick:
    case BossEventMode::EffectsLoaded:
        break;
    }
}

void GaryMoguBoss::StepGaryCollapse(GaryMoguEncounterState& state, i32 sampled_height,
                                    spells::PsxPrimEmitter* emitter) {
    if (state.gary.collapse_step == 0u) {
        if (emitter != nullptr) {
            emitter->EmitAreaCellSetPalette(kBoss001CharCellGary, kBoss001CharPalette);
        }
        state.gary.collapse_step = 1u;
        return;
    }
    if (state.gary.collapse_step == 1u) {
        if (state.work_timer == 0u) {
            state.gary.pos_y_fixed += kBoss001CoordHalf;
            state.gary.pos_z_int = sampled_height;
            state.gary.scene_record = kBoss001CharSceneRecord;
            state.gary.active_scripts = kBossGaryCharredScripts;
            state.gary.mirror = false;
            state.gary.script_id = 1u;
            state.gary.charred = true;
            state.battle_result |= kBoss001BattleResultCharredBit;
            if (emitter != nullptr) {
                emitter->EmitAreaCellSetPalette(kBoss001CharCellFloor, kBoss001CharPalette);
            }
            state.gary.collapse_step = 2u;
        }
    }
}

void GaryMoguBoss::StepMoguCollapse(GaryMoguEncounterState& state, i32 sampled_height) noexcept {
    if (state.mogu.collapse_step == 0u) {
        state.work_timer = kBoss001MoguCharTimer;
        state.mogu.collapse_step = 1u;
        return;
    }
    if (state.mogu.collapse_step == 1u) {
        if (state.work_timer > 0u) --state.work_timer;
        if (state.work_timer == 0u) {
            state.mogu.pos_y_fixed += kBoss001CoordHalf;
            state.mogu.pos_z_int = sampled_height;
            state.mogu.scene_record = kBoss001CharSceneRecord;
            state.mogu.active_scripts = kBossMoguCharredScripts;
            state.mogu.mirror = false;
            state.mogu.script_id = 0u;
            state.mogu.charred = true;
            state.mogu.collapse_step = 2u;
        }
    }
}

GaryMoguEndingResult GaryMoguBoss::ChooseBattleEnding(const GaryMoguEncounterState& state, u8 current_step,
                                                      u8 current_sub_step, bool defeat) noexcept {
    (void)state;
    if (defeat) {
        return GaryMoguEndingResult{
            .scenario_step = kBoss001DefeatScenarioStep,
            .scenario_sub_step = kBoss001DefeatScenarioSubStep,
            .end_to_area = true,
        };
    }
    return GaryMoguEndingResult{
        .scenario_step = current_step,
        .scenario_sub_step = static_cast<u8>(current_sub_step + 1u),
        .end_to_area = true,
    };
}

void GaryMoguBoss::EndBattleRestoreCharredActors(GaryMoguEncounterState& state) noexcept {
    state.gary.visible_in_area = true;
    state.gary.scene_record = kBoss001CharSceneRecord;
    state.gary.mirror = false;
    state.gary.script_id = 1u;
    state.gary.charred = true;

    state.mogu.visible_in_area = true;
    state.mogu.scene_record = kBoss001CharSceneRecord;
    state.mogu.mirror = false;
    state.mogu.script_id = 0u;
    state.mogu.charred = true;
}

} // namespace bof3::story::boss
