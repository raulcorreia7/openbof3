#include "session_battle_selection.h"

MATCH u8 Battle_SlotIsBlocked(u32 slot) {
    struct BattleSelectionState state;

    battle_selection_read_state(&state);
    return (u8)session_battle_selection_blocked(&state, (unsigned)slot);
}

MATCH u32 Battle_TargetNext(u32 start_slot) {
    struct BattleSelectionState state;

    battle_selection_read_state(&state);
    return (u32)session_battle_selection_target_next(&state, (unsigned)start_slot);
}

MATCH u8 Battle_TargetPrev(u8 slot) {
    struct BattleSelectionState state;

    battle_selection_read_state(&state);
    return (u8)session_battle_selection_target_prev(&state, (unsigned)slot);
}

MATCH u8 Battle_CanBattlerCommand(u32 battler_index) {
    struct BattleSelectionState state;

    battle_selection_read_state(&state);
    return (u8)session_battle_selection_can_command(&state, (unsigned)battler_index);
}

MATCH u8 Battle_CanBattlerAct(u32 battler_index) {
    struct BattleSelectionState state;

    battle_selection_read_state(&state);
    return (u8)session_battle_selection_can_act(&state, (unsigned)battler_index);
}
