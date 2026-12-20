#include "session_round_end.h"

static u8 round_end_recover_status_impl(int enemy, u16 status_bit, u32 multi_msg, u32 single_msg) {
    u8 start;
    u8 end;
    u8 index;
    u8 count;
    u8 last_index;
    u8 unlocked;
    u16 status;
    u8 counter;
    u8 recovered;
    struct RoundEndRecovery result;
    struct RoundEndMessage message;
    u8* text;

    start = enemy ? BATTLE_PARTY_CHARACTERS_COUNT : 0u;
    end = enemy ? COMBATANT_COUNT : BATTLE_PARTY_CHARACTERS_COUNT;
    count = 0u;
    last_index = 0u;
    for (index = start; index < end; index++) {
        unlocked = Battle_GetActionLock(index);
        if (enemy) {
            status = ENEMY_COMBATANT(index).status;
            counter = ENEMY_COMBATANT(index).turn.counter;
        } else {
            status = g_Game.members[index].chr.status;
            counter = g_Game.members[index].u.turn.counter;
        }
        if (session_round_end_status_applies(unlocked == 0u ? 1 : 0, (unsigned)status, (unsigned)status_bit) == 0)
            continue;
        recovered = Battle_RollStatusRecovery(index);
        result = session_round_end_recover_status((unsigned)status, (unsigned)counter, (unsigned)status_bit,
                                                  recovered != 0u ? 1 : 0);
        if (enemy) {
            ENEMY_COMBATANT(index).turn.counter = result.counter;
            ENEMY_COMBATANT(index).status = result.status;
        } else {
            g_Game.members[index].u.turn.counter = result.counter;
            g_Game.members[index].chr.status = result.status;
        }
        if (result.recovered) {
            last_index = index;
            count += 1u;
        }
    }

    if (count != 0u) {
        Battle_OpenPanel();
        message = session_round_end_recovery_message((unsigned)count, multi_msg, single_msg);
        if (message.single) {
            if (enemy)
                Battle_SetTextEnemyName(last_index);
            else
                Battle_SetTextPartyName(last_index);
        }
        text = UI_MessageGetText(message.event_id);
        Battle_QueueEvent(2u, 0u, 0u, 45u, text);
        return 1u;
    }
    return 0u;
}

MATCH static u8 Battle_RecoverPartySleep(void) {
    return round_end_recover_status_impl(0, STATUS_SLEEPING, 0x26u, 0x25u);
}

MATCH static u8 Battle_RecoverEnemySleep(void) {
    return round_end_recover_status_impl(1, STATUS_SLEEPING, 0x27u, 0x25u);
}

MATCH static u8 Battle_RecoverPartyConfusion(void) {
    return round_end_recover_status_impl(0, STATUS_CONFUSED, 0x29u, 0x28u);
}

MATCH static u8 Battle_RecoverEnemyConfusion(void) {
    return round_end_recover_status_impl(1, STATUS_CONFUSED, 0x2Au, 0x28u);
}

MATCH static u8 Battle_ApplyPartyPoison(void) {
    u8 index;
    u8 count;
    u8 unlocked;
    u16 status;
    struct RoundEndFollowUp follow;

    count = 0u;
    follow = session_round_end_poison_followup();
    for (index = 0u; index < BATTLE_PARTY_CHARACTERS_COUNT; index++) {
        unlocked = Battle_GetActionLock(index);
        status = g_Game.members[index].chr.status;
        if (session_round_end_status_applies(unlocked == 0u ? 1 : 0, (unsigned)status, (unsigned)STATUS_POISONED) == 0)
            continue;
        g_Game.members[index].u.turn.ap_change = 0u;
        g_Game.members[index].u.turn.hp_change = 0u;
        Battle_SetPoisonDamage(index);
        count += 1u;
        g_Game.members[index].header.mode = (u8)follow.mode;
        g_Game.members[index].header.step = (u8)follow.step;
        g_Game.members[index].pick.vars = (u8)follow.pick;
        g_Game.members[index].sub.sub_step = (u8)follow.sub_step;
        g_Game.members[index].u.turn.target_flags = (u8)follow.target_flags;
        Battle_SetSlotPending(index);
    }

    for (index = BATTLE_PARTY_CHARACTERS_COUNT; index < COMBATANT_COUNT; index++) {
        unlocked = Battle_GetActionLock(index);
        status = ENEMY_COMBATANT(index).status;
        if (session_round_end_status_applies(unlocked == 0u ? 1 : 0, (unsigned)status, (unsigned)STATUS_POISONED) == 0)
            continue;
        ENEMY_COMBATANT(index).turn.ap_change = 0u;
        ENEMY_COMBATANT(index).turn.hp_change = 0u;
        Battle_SetPoisonDamage(index);
        count += 1u;
        ENEMY_COMBATANT(index).header.mode = (u8)follow.mode;
        ENEMY_COMBATANT(index).header.step = (u8)follow.step;
        ENEMY_COMBATANT(index).pick = (u8)follow.pick;
        ENEMY_COMBATANT(index).sub_step = (u8)follow.sub_step;
        ENEMY_COMBATANT(index).turn.target_flags = (u8)follow.target_flags;
        Battle_SetSlotPending(index);
    }

    if (count != 0u) {
        Battle_OpenPanel();
        Battle_QueueEvent(2u, 0u, 0u, 45u, UI_MessageGetText(BATTLE_TEXT_POISON_DAMAGE));
        return 1u;
    }
    return 0u;
}

MATCH static u8 Battle_ApplyTurnDamage(void) {
    u8 slot;
    u8 unlocked;
    struct RoundEndTurn turn;
    struct RoundEndTurn enemy_turn;
    struct RoundEndFollowUp follow;

    for (slot = 0; slot < BATTLE_PARTY_CHARACTERS_COUNT; slot++) {
        unlocked = Battle_GetActionLock(slot);
        if (unlocked != 0u) continue;
        turn = session_round_end_party_turn(
            (unsigned)g_SaveData.party.formation, (unsigned)g_Game.members[slot].chr.character_id,
            (g_Game.members[slot].u.turn.action_flags.volatile_value & BATTLER_ACTION_DRAGON_FORM) != 0u ? 1 : 0,
            (unsigned)g_Battle.dragon_form, (unsigned)g_Game.members[slot].chr.equip.weapon,
            (unsigned)g_Game.members[slot].chr.equip.armor, (unsigned)g_Game.members[slot].chr.equip.accessories[0],
            (unsigned)g_Game.members[slot].chr.equip.accessories[1], (unsigned)g_Game.members[slot].chr.status,
            (unsigned)g_Game.members[slot].chr.hp, (unsigned)g_Game.members[slot].chr.stats.max_hp);
        g_Game.members[slot].u.turn.hp_change = turn.hp_change;
        g_Game.members[slot].u.turn.ap_change = turn.ap_change;
        HOOK_UPDATE(HOOK_TURN_REGEN_HP, g_Game.members[slot].u.turn.hp_change, slot);
        HOOK_UPDATE(HOOK_TURN_REGEN_AP, g_Game.members[slot].u.turn.ap_change, slot);
        if (session_round_end_turn_active(g_Game.members[slot].u.turn.hp_change,
                                          g_Game.members[slot].u.turn.ap_change) == 0)
            continue;
        follow = session_round_end_turn_followup(g_Game.members[slot].u.turn.hp_change,
                                                 g_Game.members[slot].u.turn.ap_change);
        g_Game.members[slot].header.mode = (u8)follow.mode;
        g_Game.members[slot].header.step = (u8)follow.step;
        g_Game.members[slot].pick.vars = (u8)follow.pick;
        g_Game.members[slot].sub.sub_step = (u8)follow.sub_step;
        g_Game.members[slot].u.turn.target_flags = (u8)follow.target_flags;
        Battle_SetSlotPending(slot);
    }

    for (slot = BATTLE_PARTY_CHARACTERS_COUNT; slot < COMBATANT_COUNT; slot++) {
        unlocked = Battle_GetActionLock(slot);
        if (unlocked != 0u) continue;
        enemy_turn = session_round_end_enemy_turn((unsigned)ENEMY_COMBATANT(slot).status,
                                                  (unsigned)ENEMY_COMBATANT(slot).stats.max_hp);
        ENEMY_COMBATANT(slot).turn.hp_change = enemy_turn.hp_change;
        ENEMY_COMBATANT(slot).turn.ap_change = enemy_turn.ap_change;
        HOOK_UPDATE(HOOK_TURN_REGEN_HP, ENEMY_COMBATANT(slot).turn.hp_change, (slot));
        HOOK_UPDATE(HOOK_TURN_REGEN_AP, ENEMY_COMBATANT(slot).turn.ap_change, (slot));
        if (session_round_end_turn_active(ENEMY_COMBATANT(slot).turn.hp_change,
                                          ENEMY_COMBATANT(slot).turn.ap_change) == 0)
            continue;
        follow = session_round_end_turn_followup(ENEMY_COMBATANT(slot).turn.hp_change,
                                                 ENEMY_COMBATANT(slot).turn.ap_change);
        ENEMY_COMBATANT(slot).header.mode = (u8)follow.mode;
        ENEMY_COMBATANT(slot).header.step = (u8)follow.step;
        ENEMY_COMBATANT(slot).pick = (u8)follow.pick;
        ENEMY_COMBATANT(slot).sub_step = (u8)follow.sub_step;
        ENEMY_COMBATANT(slot).turn.target_flags = (u8)follow.target_flags;
        Battle_SetSlotPending(slot);
    }
    return g_BattlePendingSlotFlags != 0u;
}
