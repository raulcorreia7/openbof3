#include "session_entry.h"

static void session_draw_config(int level) {
    Menu_DrawHeaderBar(MENU_HEADER_X, (16 - level * 16) & 0xFFF0, MENU_HEADER_WIDTH, MENU_HEADER_HEIGHT,
                       g_SaveData.window_style);
    Menu_DrawConfigWindow((level << 6) | 0x1C, 0x40);
    Menu_DrawConfigCommandRow(0, 0x70, 0x26 - level * 16);
}

MATCH void Menu_ConfigSlideOut(void) {
    Menu_DrawClutStrip(g_SaveData.window_clut);
    if (g_GameMode == GAME_MODE_FIELD) {
        session_draw_config(0);
        UI_ModeSet(UI_MODE_FADE_OUT);
        D_8014865F = (u8)session_entry_step(CLOSE_NEW_GAME).remaining;
        g_MenuConfigStep += 1;
    } else {
        const EntryStep step = session_entry_step(CLOSE_CAMP);
        session_draw_config((int)step.level - 1);
        g_MenuSelectValue = (u8)step.level;
        if (step.resume_camp) g_MenuPhaseSubStep += 1;
    }
}

MATCH void Menu_StartNewGame(void) {
    const EntryStep step = session_entry_step(COUNT_DOWN);
    D_8014865F = step.launch ? (u8)-1 : (u8)step.remaining;
    if (step.launch) {
        unsigned i;
        g_SaveData.scene_step = 0;
        g_GameArea.area_id = 0xFFFF;
        Scene_Start(SCENARIO_NEW_GAME);
        // Only the first flag word of each row resets after the opening script returns.
        for (i = sizeof(g_SaveData.scene_flag_rows) / sizeof(g_SaveData.scene_flag_rows[0]); i > 0; --i)
            memset(g_SaveData.scene_flag_rows[i - 1], 0, sizeof(u32));
        HOOK_EVENT(HOOK_NEW_GAME);
        SYS_ThreadReplace(Game_UpdateMain);
    }
    if (WINDOW_EFFECT_BUSY()) {
        Menu_DrawClutStrip(g_SaveData.window_clut);
        session_draw_config(0);
    }
}
