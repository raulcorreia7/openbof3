#include "session_battle_selection.h"

MATCH void Battle_BuildCommandOrder(void) {
    struct BattleSelectionState state;
    unsigned count;

    battle_selection_read_state(&state);
    count = session_battle_selection_build_command_order(&state, g_Battle.command_order, BATTLE_PARTY_CHARACTERS_COUNT);
    g_Battle.command_count = (u8)count;
}
