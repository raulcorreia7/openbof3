#include "session_battle_selection.h"

MATCH void Battle_NextCommandMember(void) {
    struct BattleSelectionState state;
    struct BattleSelectionMember result;
    u8 index;
    u8 mode;

    if (EMI_IsReady() == 0) {
        return;
    }
    if (g_Battle.command_count == 0) {
        g_PadStates[0].held = 0;
    }
    battle_selection_read_state(&state);
    result =
        session_battle_selection_next_command_member(&state, g_Battle.command_order, BATTLE_PARTY_CHARACTERS_COUNT,
                                                     (unsigned)g_Battle.command_count, (unsigned)g_Battle.member_index);
    g_Battle.command_count = (u8)result.count;
    g_Battle.member_index = result.member_index;
    if (result.finished == 0) {
        index = result.member;
        g_BattleMessageSlot = &g_Game.members[index];
        g_BattleActorTurn = &g_Game.members[index].u.turn;
        Battle_ShowMessage(&g_Game.members[index]);
        g_Battle.phase.step += 1;
        g_UIPanelTasks[4].state = 1;
        g_UIPanelTasks[3].state = 1;
        g_UIPanelTasks[2].state = 1;
        return;
    }
    g_Battle.selection = 0;
    g_Battle.cursor.gene.row = 0;
    mode = g_Battle.phase.mode;
    g_Battle.step_counter = 0xE;
    g_Battle.phase.step = 0;
    g_Battle.phase.mode = mode + 1;
}
