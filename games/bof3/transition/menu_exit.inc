#include "session_menu.h"

static void session_rebuild_member(unsigned index) {
    Char_RebuildStats(&g_SaveData.characters[index]);
}

MATCH void Menu_ExitCamp(void) {
    unsigned i;
    u8 rolls[CHAR_INDEX_COUNT];
    const ExitRoster roster = {rolls, CHAR_INDEX_COUNT, g_CharStatBonuses, CHAR_STAT_BONUS_COUNT, rand,
                               session_rebuild_member};
    for (i = 0; i < CHAR_INDEX_COUNT; ++i) rolls[i] = s_PanelIconSelectors[i * 3 + 2];

    switch (session_leave_start(WINDOW_EFFECT_IDLE(), &roster)) {
    case EXIT_WAIT:
        return;
    case EXIT_CONFIG:
        g_GameEntrySubstate = MENU_CAMP_STEP_INIT;
        ++g_GameMode;
        break;
    case EXIT_RESUME:
        SYS_ThreadReplace(Game_UpdateMain);
        break;
    }
    g_MenuStep.state = 0;
    g_MenuConfigStep = 0;
    g_MenuSelectRow = 0;
}
