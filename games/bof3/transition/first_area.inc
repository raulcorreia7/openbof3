#include "session_entry.h"
#include "session_whelp.h"

MATCH static void Scene_ModeStart(void) {
    Scene_RunScenario(0);
    {
        const EntryStep spawn = session_entry_step(REQUEST_MINE);
        Game_RequestAreaChange(AREA_ID_DAUNA_MINE_WHELP, TO_COORD(spawn.x), TO_COORD(spawn.y), FACING_RIGHT);
        g_SaveData.area_id = AREA_ID_DAUNA_MINE_WHELP;
        g_SaveData.entry_x = TO_COORD(spawn.x);
        g_SaveData.entry_y = TO_COORD(spawn.y);
        g_SaveData.entry_facing = FACING_RIGHT;
    }
    g_ScenarioState.step = 5;
    g_ScenarioState.sub_step = 0;
    memset(g_SaveData.battle_target_rows, 0xFF, sizeof(g_SaveData.battle_target_rows));
    memset(g_SaveData.gene_combos, 0xFF, sizeof(g_SaveData.gene_combos));
    g_GameFlags |= GAME_FLAG_MENU_LOCK;
    while (EMI_IsReady() == 0) SYS_ThreadWait(1U);
    g_ScriptVarsReq.word = 0;
    g_ScenarioMode = 1;
}
