#include "session_battle_turn_vitals.h"

MATCH void Battle_EnemyApplyHPChange(void) {
    BattleTurnVitalsHpInput input;
    BattleTurnVitalsHpResult result;
    u16 amount;
    u16 cap;

    input.hp = g_BattleCurrentEnemy->hp;
    input.max_hp = g_BattleCurrentEnemy->stats.max_hp;
    input.change = g_BattleCurrentEnemy->turn.hp_change;
    input.status = g_BattleCurrentEnemy->status;
    input.target_flags = g_BattleCurrentEnemy->turn.target_flags;
    result = session_battle_turn_vitals_apply_enemy_hp(input);
    if (result.lethal != 0u) {
        g_BattleCurrentEnemy->hp = 0;
        g_BattleCurrentEnemy->status = result.status;
    } else {
        if (result.cue == BATTLE_TURN_VITALS_CUE_ENEMY_HEAL) {
            SND_SEPlay(EMI_SE_ID(SND_BANK_AREA, 6));
        }
        amount = (u16)result.remaining;
        cap = g_BattleCurrentEnemy->stats.max_hp;
        g_BattleCurrentEnemy->hp = (u16)session_battle_turn_vitals_cap_hp((int64_t)amount, (int64_t)cap);
    }
    if (result.queue_hp != 0u) {
        Battle_QueueAction(g_BattleCurrentEnemy->turn.hp_change, SELF(PartyMember)->slot);
    }
    Battle_IsEnemyBlocked();
    SELF(PartyMember)->sub.sub_step = SELF(PartyMember)->sub.sub_step + 1;
}

MATCH void Battle_EnemyPayCommandAP(void) {
    BattleTurnVitalsCommandInput input;
    BattleTurnVitalsCommandResult result;

    input.ap = g_BattleCurrentEnemy->ap;
    input.cost = g_Battle.ap_cost;
    input.command_type = g_BattleCurrentEnemy->turn.command.type;
    result = session_battle_turn_vitals_pay_command(input);
    g_BattleCurrentEnemy->ap = (u16)result.ap;
    if (result.paid != 0u) {
        g_Battle.flags |= BATTLE_STATE_AP_PAID;
    }
    g_BattleCurrentEnemy->turn.command.type = result.command_type;
    if ((g_AbilityTraits[g_Battle.action_id].mask & BATTLE_ABILITY_ATTACK_POSE) == 0u) {
        Battle_IsEnemyBlockedOnce();
    }
    SELF(PartyMember)->header.step += 1;
}
