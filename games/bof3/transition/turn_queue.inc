#include "session_turn_queue.h"

void turn_queue_set_member_index(unsigned member) {
    if (member < PARTY_SLOT_COUNT) g_Battle.member_index = (u8)member;
}
unsigned turn_queue_member_index(void) {
    return (unsigned)g_Battle.member_index;
}

void turn_queue_set_command_type(unsigned member, unsigned type) {
    if (member >= PARTY_SLOT_COUNT) return;
    g_Game.members[member].u.turn.command.type = (u8)type;
}

void turn_queue_set_command_target(unsigned member, unsigned target) {
    if (member >= PARTY_SLOT_COUNT) return;
    g_Game.members[member].u.turn.command.target = (u8)target;
}

void turn_queue_set_command_count(unsigned count) {
    g_Battle.command_count = (u8)count;
}

void turn_queue_clear_reprisal_pending(void) {
    g_Battle.flags &= ~BATTLE_STATE_REPRISAL_PENDING;
}

unsigned turn_queue_filter_crit_chance(unsigned chance, unsigned slot) {
    return (u8)HOOK_VALUE(HOOK_CRIT_CHANCE, (u8)chance, (int)slot, 1);
}

int turn_queue_roll_percent(void) {
    return (int)RANDOM_PERCENT();
}

MATCH void Battle_CancelTurn(u8 battler_index) {
    struct TurnQueueCancel cancel;

    if (battler_index >= COMBATANT_COUNT) return;
    if (BATTLER_IS_PLAYER(battler_index)) {
        cancel = session_turn_queue_cancel(1, g_Game.members[battler_index].u.turn.damage_flags.value,
                                           (unsigned)g_Game.members[battler_index].u.turn.command.type,
                                           g_Game.members[battler_index].u.turn.action_flags.value);
        g_Game.members[battler_index].u.turn.damage_flags.value = cancel.damage_flags;
        g_Game.members[battler_index].u.turn.command.type = (u8)cancel.command_type;
        g_Game.members[battler_index].u.turn.action_flags.value = cancel.action_flags;
    } else {
        cancel = session_turn_queue_cancel(0, ENEMY_COMBATANT(battler_index).turn.damage_flags.value,
                                           (unsigned)ENEMY_COMBATANT(battler_index).turn.command.type,
                                           ENEMY_COMBATANT(battler_index).turn.action_flags.value);
        ENEMY_COMBATANT(battler_index).turn.command.type = (u8)cancel.command_type;
        ENEMY_COMBATANT(battler_index).turn.damage_flags.value = cancel.damage_flags;
    }

    if (g_Battle.turn_count <= sizeof(g_Battle.turn_order))
        session_turn_queue_clear_turn(g_Battle.turn_order, (unsigned)g_Battle.turn_count, (unsigned)battler_index);
}

MATCH void Battle_InsertTurnFirst(s8 battler) {
    g_Battle.turn_cursor =
        (u8)session_turn_queue_insert_first((unsigned)g_Battle.turn_cursor, (unsigned)(u8)battler, g_Battle.turn_order,
                                            (unsigned)sizeof(g_Battle.turn_order));
}

MATCH void Battle_QueueAttackCommands(void) {
    (void)session_turn_queue_queue_attacks((unsigned)g_Battle.command_count, g_Battle.command_order,
                                           (unsigned)sizeof(g_Battle.command_order),
                                           (unsigned)BATTLE_PARTY_CHARACTERS_COUNT);
}

/* Reads each reprisal input only when its guard is reached; pending short-circuits
 * before g_Game.current is dereferenced. */
unsigned turn_queue_reprisal_read(enum TurnQueueReprisalField field) {
    switch (field) {
    case TURN_QUEUE_REPRISAL_PENDING:
        return (g_Battle.flags & BATTLE_STATE_REPRISAL_PENDING) != 0u;
    case TURN_QUEUE_REPRISAL_EXAMINING:
        return (g_Game.current->u.turn.damage_flags.value & BATTLER_DAMAGE_EXAMINING) != 0u;
    case TURN_QUEUE_REPRISAL_ACTIVE:
        return (g_Game.current->u.turn.damage_flags.value & BATTLER_DAMAGE_REPRISAL) != 0u;
    case TURN_QUEUE_REPRISAL_ACTIVE_BATTLER:
        return (unsigned)g_Battle.active_battler;
    case TURN_QUEUE_REPRISAL_PARTY_COUNT:
        return (unsigned)BATTLE_PARTY_CHARACTERS_COUNT;
    case TURN_QUEUE_REPRISAL_BLOCKED:
        return HAS_STATUS(*g_Game.current, STATUS_PARALYZED | STATUS_CONFUSED | STATUS_SLEEPING |
                                          STATUS_EGG | STATUS_KO);
    case TURN_QUEUE_REPRISAL_ACTION_TYPE:
        return (unsigned)g_Battle.action_type;
    case TURN_QUEUE_REPRISAL_ACTION_ID:
        return (unsigned)g_Battle.action_id;
    case TURN_QUEUE_REPRISAL_ACTION_LOCK:
        return (unsigned)g_Battle.action_lock;
    case TURN_QUEUE_REPRISAL_EXEMPT:
        return (g_Game.current->u.turn.action_flags.value & BATTLER_ACTION_SUPPRESSION_EXEMPT) != 0u;
    case TURN_QUEUE_REPRISAL_CHANCE:
        return (unsigned)g_Game.current->chr.stats.reprisal_chance;
    case TURN_QUEUE_REPRISAL_SLOT:
        return (unsigned)g_Game.current->slot;
    }
    return 0u;
}

MATCH u8 Battle_CanPartyReprisal(void) {
    HOOK_FUNC(HOOK_FUNC_BATTLE_CAN_PARTY_REPRISAL, u8);
    return (u8)session_turn_queue_can_party_reprisal();
}
