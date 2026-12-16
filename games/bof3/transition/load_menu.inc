#include "session_menu.h"

MATCH void Menu_LoadGameChooseCard(void) {
    Menu_DrawClutStrip(g_SaveData.window_clut);
    MENU_DRAW_HEADER();
    WinDrawCueText(28, 21, 0xAA);
    Menu_DrawCardPanel(0x62, 0x4C, g_LoadGamePortMask, g_SaveCardPort, 0);
    const u8 previous = g_SaveCardPort;
    const unsigned port = session_load_card(previous, g_LoadGameFirstPort, g_LoadGameSecondPort,
                                            g_PadStates[0].pressed & (PADLup | PADLdown));
    if (port != previous && (port == g_LoadGameFirstPort || port == g_LoadGameSecondPort)) {
        g_SaveCardPort = (u8)port;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 1));
    }
    const u16 pressed = g_PadStates[0].pressed;
    switch (session_load_action(pressed & g_InputMasks[MENU_INPUT_CONFIRM], pressed & g_InputMasks[MENU_INPUT_CANCEL], 1)) {
    case LOAD_ACCEPT:
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
        g_MenuStartTimer = 2;
        g_LoadGamePromptMessage = 5;
        g_MenuStartReturnStep = g_MenuCampStep + 1;
        g_MenuCampStep = 0xE;
        break;
    case LOAD_BACK:
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6));
        g_MenuCampStep = 0;
        g_GameEntrySubstate = 1;
        break;
    default: break;
    }
}

MATCH void Menu_LoadGameChooseSlot(void) {
    Menu_DrawClutStrip(g_SaveData.window_clut);
    MENU_DRAW_HEADER();
    UI_TextDraw(28, 21, UI_TEXT_NORMAL, TEXT_LENGTH_MAX, UI_MessageGetText(GAME_TEXT_LOAD_WHICH_FILE));
    SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 1U);
    const s32 repeated = INPUT_REPEATED(g_PadStates[0].pressed, (PADLup | PADLdown));
    const unsigned slot = session_load_slot(g_SaveSlotFirst, g_SaveSlotCount, repeated & PADLup, repeated & PADLdown);
    if (slot != g_SaveSlotFirst && slot < g_SaveSlotCount && slot < LOAD_SLOT_CAPACITY) {
        g_SaveSlotFirst = (u8)slot;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 1));
    }
    // A movement sound can run hooks. Re-read the active cursor before inspecting the row.
    const u16 pressed = g_PadStates[0].pressed;
    const unsigned row = g_SaveSlotFirst;
    const int occupied = row < g_SaveSlotCount && row < LOAD_SLOT_CAPACITY && g_SaveSlots[row].bytes.card_index != GAME_NONE;
    switch (session_load_action(pressed & g_InputMasks[MENU_INPUT_CONFIRM], pressed & g_InputMasks[MENU_INPUT_CANCEL], occupied)) {
    case LOAD_ACCEPT:
        if (!occupied) break;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
        g_MenuYesNoCursor = 1;
        ++g_MenuCampStep;
        break;
    case LOAD_EMPTY:
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 7));
        break;
    case LOAD_BACK:
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6));
        g_MenuCampStep = 0xC;
        break;
    case LOAD_WAIT: break;
    }
}
