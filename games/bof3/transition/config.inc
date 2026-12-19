#include "session_menu.h"

// START.EMI stores the six remappable actions in both the binding and drawing tables.
enum { CONFIG_FIRST_BUTTON = 8 };

static void session_begin_config(void) {
    const ConfigValues initial = {g_SaveData.message_speed, g_SaveData.window_style, g_SaveData.window_clut, g_SndMono,
                                  g_SaveData.auto_run};
    session_config_reset(g_GameMode == GAME_MODE_FIELD, initial, g_MenuConfigGroupLabelCounts, MENU_CONFIG_BUTTON_SLOTS);
}

static ConfigKeys session_config_keys(int editing, int buttons) {
    const u16 pressed = g_PadStates[0].pressed;
    return (ConfigKeys){.editing = editing != 0,
                        .up = (buttons & PADLup) != 0,
                        .down = (buttons & PADLdown) != 0,
                        .left = (buttons & PADLleft) != 0,
                        .right = (buttons & PADLright) != 0,
                        .accept = (pressed & g_InputMasks[INPUT_SLOT_CONFIRM]) != 0,
                        .cancel = (pressed & g_InputMasks[INPUT_SLOT_CANCEL]) != 0,
                        .start = (pressed & PADstart) != 0};
}

static void session_config_apply(ConfigView view) {
    if (view.first >= 0) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, view.first));
    if (view.second >= 0) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, view.second));
    if (view.third >= 0) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, view.third));
    g_MenuSelectRow = view.row;
    g_MenuSelectValue = view.timer;
    g_MenuPhaseState = view.phase;
    if (view.closing) g_MenuConfigStep = 0;
}

static void session_config_values(ConfigView view) {
    g_SaveData.message_speed = view.values.speed;
    g_SaveData.window_style = view.values.style;
    g_SaveData.window_clut = view.values.color;
    g_SndMono_nv = view.values.mono;
    g_SaveData.auto_run = view.values.run;
    if (view.audio) {
        if (view.values.mono)
            SsSetMono();
        else
            SsSetStereo();
    }
}

MATCH void Menu_ConfigChooseHeader(void) {
    g_MenuSelectValue = 0;
    Menu_DrawClutStrip(g_SaveData.window_clut);
    Menu_DrawHeaderBar(MENU_HEADER_X, 16, MENU_HEADER_WIDTH, MENU_HEADER_HEIGHT, g_SaveData.window_style);
    WinDrawCueText(28, 19, (u16)((s8)g_MenuSelectRow + 0xBC));
    Menu_DrawConfigWindow(0x1C, 0x40);
    Menu_DrawConfigCommandRow(0xFF, 0x70, 0x26);
    UI_CursorDraw(((s8)g_MenuSelectRow * 0x30 + 0x76) & 0xFFFE, 42, 0);
    const s32 repeated = INPUT_REPEATED(g_PadStates[0].pressed, INPUT_DIRECTIONAL);
    const ConfigView view = session_config_step(session_config_keys(0, repeated));
    session_config_apply(view);
    if (!view.reset) return;

    Menu_DrawConfigCommandRow(view.row, 0x70, 0x26);
    UI_CursorDraw((view.row * 0x30 + 0x76) & 0xFFFE, 42, 0);
    session_config_values(view);
    g_InputMasks[INPUT_SLOT_SPEAK] = PADRdown | PADL2 | PADR2;
    g_InputMasks[INPUT_SLOT_MOVE] = PADRright;
    g_InputMasks[INPUT_SLOT_ACTION] = PADRup;
    g_InputMasks[INPUT_SLOT_MENU] = PADRleft;
    g_InputMasks[INPUT_SLOT_VIEW] = PADR1;
    g_InputMasks[INPUT_SLOT_CHANGE] = PADL1;
    g_SndBGMMuted    = 0;
    g_BattlePanelOff = 0;
}

MATCH void Menu_ConfigChooseOption(void) {
    Menu_DrawClutStrip(g_SaveData.window_clut);
    Menu_DrawHeaderBar(MENU_HEADER_X, 16, MENU_HEADER_WIDTH, MENU_HEADER_HEIGHT, g_SaveData.window_style);
    WinDrawCueText(28, 19, (u16)((s8)g_MenuSelectRow + 0xBC));
    Menu_DrawConfigWindow(0x1C, 0x40);
    Menu_DrawConfigCommandRow(g_MenuSelectRow, 0x70, 0x26);
    const ConfigView edit = session_config_step(session_config_keys(1, g_PadStates[0].pressed));
    session_config_apply(edit);
    if (edit.entering) return;
    if (edit.first >= 0) session_config_values(edit);
    const s32 repeated = INPUT_REPEATED(g_PadStates[0].pressed, INPUT_DIRECTIONAL);
    session_config_apply(session_config_step(session_config_keys(0, repeated)));
}

MATCH void Menu_ConfigChooseButtons(void) {
    Menu_DrawClutStrip(g_SaveData.window_clut);
    Menu_DrawHeaderBar(MENU_HEADER_X, 16, MENU_HEADER_WIDTH, MENU_HEADER_HEIGHT, g_SaveData.window_style);
    Menu_DrawConfigWindow(0x1C, 0x40);
    Menu_DrawConfigCommandRow(g_MenuSelectRow, 0x70, 0x26);
    const s32 cue = (s8)g_MenuSelectRow;
    if (cue != 9)
        WinDrawCueText(28, 19, (u16)(cue + 0xBC));
    else
        WinDrawCueText(28, 19, g_SaveData.auto_run == 0 ? 0xC5 : 0xCA);
    Menu_DrawButtonConfigWindow(0xA8, 0x62);
    UI_CursorDraw(176, (((s8)g_MenuSelectRow - CONFIG_FIRST_BUTTON) * 0x12 + 0x6A) & 0xFFFE, 0);

    const u16 pressed = g_PadStates[0].pressed;
    ConfigKeys keys = session_config_keys(1, pressed);
    keys.assignment = pressed & (PADRup | PADRdown | PADRleft | PADRright | PADL1 | PADR1);
    if (keys.assignment) {
        u16 bindings[MENU_CONFIG_BUTTON_SLOTS];
        unsigned i;
        for (i = 0; i < MENU_CONFIG_BUTTON_SLOTS; ++i) bindings[i] = g_InputMasks[g_MenuConfigInputSlots[i]];
        keys.bindings = bindings;
        keys.count = MENU_CONFIG_BUTTON_SLOTS;
        const ConfigView edit = session_config_step(keys);
        if (edit.row < CONFIG_FIRST_BUTTON || edit.row - CONFIG_FIRST_BUTTON >= MENU_CONFIG_BUTTON_SLOTS) return;
        session_config_apply(edit);
        g_InputMasks[INPUT_SLOT_SPEAK] &= ~(PADL2 | PADR2);
        g_InputMasks[INPUT_SLOT_CONFIRM] &= ~(PADL2 | PADR2);
        const u8 selected = g_MenuConfigInputSlots[edit.row - CONFIG_FIRST_BUTTON];
        if (edit.swap < MENU_CONFIG_BUTTON_SLOTS) g_InputMasks[g_MenuConfigInputSlots[edit.swap]] = g_InputMasks[selected];
        g_InputMasks[selected] = edit.binding;
        g_InputMasks[INPUT_SLOT_SPEAK] |= PADL2 | PADR2;
        g_InputMasks[INPUT_SLOT_CONFIRM] |= PADL2 | PADR2;
    }
    const s32 repeated = INPUT_REPEATED(pressed, INPUT_DIRECTIONAL);
    session_config_apply(session_config_step(
        session_config_keys(0, (repeated & (PADLup | PADLdown)) | (pressed & (PADLleft | PADLright)))));
}
