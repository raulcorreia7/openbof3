#include "session_battle_turn_vitals.h"

MATCH void Battle_PartyApplyHPChange(void) {
    PartyMember* entry;
    PartyMember* work;
    BattleTurnVitalsHpInput input;
    BattleTurnVitalsHpResult result;
    u16 amount;
    u16 cap;

    work = g_Game.current;
    input.hp = work->chr.hp;
    input.max_hp = work->chr.stats.max_hp;
    input.change = work->u.turn.hp_change;
    input.status = work->chr.status;
    input.target_flags = work->u.turn.target_flags;
    result = session_battle_turn_vitals_apply_party_hp(input);
    if (result.lethal != 0u) {
        work->chr.status = result.status;
        work->chr.hp = 0;
        Battle_PlayEffectSE(1);
    } else {
        if (result.cue == BATTLE_TURN_VITALS_CUE_PARTY_DAMAGE) {
            Battle_PlayEffectSE(0);
        } else if (result.cue == BATTLE_TURN_VITALS_CUE_PARTY_HEAL) {
            SND_SEQueueSelection(EMI_SE_ID(SND_BANK_AREA, 6));
        }
        entry = g_Game.current;
        amount = (u16)result.remaining;
        cap = entry->chr.stats.max_hp;
        entry->chr.hp = (u16)session_battle_turn_vitals_cap_hp((int64_t)amount, (int64_t)cap);
    }
    work = g_GameState;
    if (result.queue_hp != 0u) {
        Battle_QueueAction(work->u.turn.hp_change, SELF(PartyMember)->slot);
        work = g_Game.current;
    }
    if (result.queue_ap != 0u) {
        Battle_QueueActionEffect(work->u.turn.ap_change, SELF(PartyMember)->slot);
    }
    Battle_StepActorAnim();
    SELF(PartyMember)->sub.sub_step = SELF(PartyMember)->sub.sub_step + 1;
}

MATCH void Battle_PartyPayCommandAP(void) {
    PartyMember* work;
    BattleTurnVitalsCommandInput input;
    BattleTurnVitalsCommandResult result;

    work = g_Game.current;
    input.ap = work->chr.ap;
    input.cost = g_Battle.ap_cost;
    input.command_type = work->u.turn.command.type;
    result = session_battle_turn_vitals_pay_command(input);
    work->chr.ap = (u16)result.ap;
    if (result.paid != 0u) {
        g_Battle.flags |= BATTLE_STATE_AP_PAID;
    }
    work->u.turn.command.type = result.command_type;
    /* Equipment used as an item carries a packed category and ID beyond the ability table. */
    if (PORT(g_Battle.action_id < ABILITY_COUNT&&)(g_AbilityTraits[g_Battle.action_id].mask &
                                                   BATTLE_ABILITY_ATTACK_POSE) != 0u) {
        SELF(PartyMember)->header.step += 1;
    } else {
        Battle_IsPartyMemberBlocked();
        SELF(PartyMember)->header.step = 4;
    }
}
