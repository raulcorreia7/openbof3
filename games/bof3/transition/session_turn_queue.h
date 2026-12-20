#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct TurnQueueCancel {
    unsigned damage_flags;
    unsigned command_type;
    unsigned action_flags;
};

enum TurnQueueReprisalField {
    TURN_QUEUE_REPRISAL_PENDING,
    TURN_QUEUE_REPRISAL_EXAMINING,
    TURN_QUEUE_REPRISAL_ACTIVE,
    TURN_QUEUE_REPRISAL_ACTIVE_BATTLER,
    TURN_QUEUE_REPRISAL_PARTY_COUNT,
    TURN_QUEUE_REPRISAL_BLOCKED,
    TURN_QUEUE_REPRISAL_ACTION_TYPE,
    TURN_QUEUE_REPRISAL_ACTION_ID,
    TURN_QUEUE_REPRISAL_ACTION_LOCK,
    TURN_QUEUE_REPRISAL_EXEMPT,
    TURN_QUEUE_REPRISAL_CHANCE,
    TURN_QUEUE_REPRISAL_SLOT
};

unsigned turn_queue_reprisal_read(enum TurnQueueReprisalField field);

struct TurnQueueCancel session_turn_queue_cancel(int player, unsigned damage_flags, unsigned command_type,
                                                 unsigned action_flags);
void session_turn_queue_clear_turn(unsigned char* turn_order, unsigned count, unsigned battler);
unsigned session_turn_queue_insert_first(unsigned cursor, unsigned battler, unsigned char* turn_order,
                                         unsigned capacity);
unsigned session_turn_queue_queue_attacks(unsigned count, const unsigned char* order, unsigned order_count,
                                          unsigned party_count);
int session_turn_queue_can_party_reprisal(void);

/* Storage and callback effects implemented by the projected battle provider. */
void turn_queue_set_member_index(unsigned member);
unsigned turn_queue_member_index(void);
void turn_queue_set_command_type(unsigned member, unsigned type);
void turn_queue_set_command_target(unsigned member, unsigned target);
void turn_queue_set_command_count(unsigned count);
void turn_queue_clear_reprisal_pending(void);
unsigned turn_queue_filter_crit_chance(unsigned chance, unsigned slot);
int turn_queue_roll_percent(void);

#ifdef __cplusplus
}
#endif
