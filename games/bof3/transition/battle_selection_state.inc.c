#include "session_battle_selection.h"

typedef char CheckBattleSelectionSlots[(BATTLE_SELECTION_PARTY_SLOTS == BATTLE_PARTY_CHARACTERS_COUNT &&
                                        BATTLE_SELECTION_ENEMY_SLOTS == BATTLE_ENEMY_SLOT_COUNT &&
                                        BATTLE_SELECTION_ORDER_SLOTS == BATTLE_PARTY_CHARACTERS_COUNT)
                                           ? 1
                                           : -1];

static void battle_selection_read_state(struct BattleSelectionState* state) {
    u8 i;

    for (i = 0; i < BATTLE_PARTY_CHARACTERS_COUNT; i++) {
        state->party[i].present = (g_Game.members[i].header.flags & PARTY_MEMBER_FLAG_OCCUPIED) != 0;
        state->party[i].status = g_Game.members[i].chr.status;
        state->party[i].action_flags = g_Game.members[i].u.turn.action_flags.value;
        state->party[i].agility = g_Game.members[i].chr.stats.agility;
    }
    for (i = 0; i < BATTLE_ENEMY_SLOT_COUNT; i++) {
        state->enemies[i].present = (g_BattleEnemyBattlers[i].header.flags & 0x1u) != 0;
        state->enemies[i].status = g_BattleEnemyBattlers[i].status;
        state->enemies[i].action_flags = g_BattleEnemyBattlers[i].turn.action_flags.value;
        state->enemies[i].agility = g_BattleEnemyBattlers[i].stats.agility;
    }
    state->surprise = g_Battle.outcome.surprise;
    state->action_lock = g_Battle.action_lock;
    state->preemptive = g_Battle.preemptive_turn_active != 0;
}
