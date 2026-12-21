#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    BATTLE_SELECTION_PARTY_SLOTS = 3,
    BATTLE_SELECTION_ENEMY_SLOTS = 8,
    BATTLE_SELECTION_ORDER_SLOTS = 3,
};

struct BattleSelectionCombatant {
    uint8_t present;
    uint16_t status;
    uint32_t action_flags;
    uint16_t agility;
};

struct BattleSelectionState {
    struct BattleSelectionCombatant party[BATTLE_SELECTION_PARTY_SLOTS];
    struct BattleSelectionCombatant enemies[BATTLE_SELECTION_ENEMY_SLOTS];
    uint8_t surprise;
    uint8_t action_lock;
    uint8_t preemptive;
};

struct BattleSelectionMember {
    uint8_t member;
    unsigned count;
    uint8_t member_index;
    uint8_t finished;
};

int session_battle_selection_blocked(const struct BattleSelectionState* state, unsigned slot);
unsigned session_battle_selection_target_next(const struct BattleSelectionState* state, unsigned start_slot);
unsigned session_battle_selection_target_prev(const struct BattleSelectionState* state, unsigned slot);
int session_battle_selection_can_command(const struct BattleSelectionState* state, unsigned slot);
int session_battle_selection_can_act(const struct BattleSelectionState* state, unsigned slot);
unsigned session_battle_selection_build_command_order(const struct BattleSelectionState* state, unsigned char* order,
                                                      unsigned order_count);
struct BattleSelectionMember session_battle_selection_next_command_member(const struct BattleSelectionState* state,
                                                                          const unsigned char* order,
                                                                          unsigned order_count, unsigned command_count,
                                                                          unsigned member_index);

#ifdef __cplusplus
}
#endif
