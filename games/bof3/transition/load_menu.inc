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
    if (slot != g_SaveSlotFirst && slot < g_SaveSlotCount && slot < SAVE_SLOT_ROW_COUNT) {
        g_SaveSlotFirst = (u8)slot;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 1));
    }
    // A movement sound can run hooks. Re-read the active cursor before inspecting the row.
    const u16 pressed = g_PadStates[0].pressed;
    const unsigned row = g_SaveSlotFirst;
    const int occupied = row < g_SaveSlotCount && row < SAVE_SLOT_ROW_COUNT && g_SaveSlots[row].bytes.card_index != GAME_NONE;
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

_Static_assert(CARD_EVENT_OK == 0 && CARD_EVENT_TIMEOUT == 1 && CARD_EVENT_NEW == 2 &&
               CARD_EVENT_ERROR == 3 && CARD_EVENT_CAPACITY == 4 && SAVE_LOAD_STATUS_LOADED == 5 &&
               SAVE_LOAD_STATUS_NO_FILE == 6 && SAVE_LOAD_STATUS_BAD_CHECKSUM == 7 &&
               SAVE_LOAD_STATUS_NO_CARD == 8, "Unexpected card status layout");

MATCH void Menu_LoadGameScanCards(void) {
    Menu_DrawClutStrip(g_SaveData.window_clut);
    MENU_DRAW_HEADER();
    UI_TextDraw(28, 21, UI_TEXT_NORMAL, TEXT_LENGTH_MAX, UI_MessageGetText(GAME_TEXT_CHECKING_CARD));
    g_SaveCardPort = 0;
    SAVE_AccessFile(0, 0, 0, 0, 0);
    const int first = g_SaveCardStatus;
    g_SaveCardPort = 1;
    SAVE_AccessFile(0, 0, 0, 0, 0);
    // Both reads can yield. Resolve the world only after the second read.
    const unsigned ports = session_load_ports(first, g_SaveCardStatus);
    if (!ports) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 7));
        g_SaveCardStatus = SAVE_LOAD_STATUS_NO_CARD;
        g_MenuCampStep = 0xD;
        g_LoadGamePortMask = 0;
        return;
    }
    g_SaveCardPort = g_LoadGameFirstPort = (ports == 2);
    g_LoadGameSecondPort = (ports & 2) != 0;
    g_LoadGamePortMask = (u8)ports;
    g_MenuStartTimer = 4;
    ++g_MenuCampStep;
}

MATCH void Menu_LoadGameReportStatus(void) {
    Menu_DrawClutStrip(g_SaveData.window_clut);
    MENU_DRAW_HEADER();
    g_MenuStartReturnStep = 2;
    const LoadReport report = session_load_report(g_SaveCardStatus);
    if (report.resume == 0xF) SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 0U);
    g_LoadGamePromptMessage = report.message;
    g_MenuStartReturnStep = report.resume;
    UI_TextDraw(28, 21, UI_TEXT_NORMAL, TEXT_LENGTH_MAX,
                UI_MessageGetText(g_LoadGamePromptMessage + GAME_TEXT_NEW_GAME));
    const LoadResponse response = session_load_response(g_PadStates[0].pressed & g_InputMasks[MENU_INPUT_CONFIRM],
                                                        g_MenuStartReturnStep == 0xF, g_MenuSelectValue);
    if (response == LOAD_COUNTDOWN || response == LOAD_EXPIRE) --g_MenuSelectValue;
    if (response == LOAD_COUNTDOWN || response == LOAD_HOLD) return;
    if (response == LOAD_ACKNOWLEDGE) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
    g_GameEntrySubstate = report.scene;
    g_MenuCampStep = g_MenuStartReturnStep;
}

MATCH void Menu_LoadGameConfirm(void) {
    Menu_DrawClutStrip(g_SaveData.window_clut);
    MENU_DRAW_HEADER();
    WinDrawCueText(28, 21, 0xB9);
    SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 0);
    const int decided = Menu_ChooseYesNo() & BYTE_MASK;
    const LoadAction answer = session_load_action(decided && g_MenuYesNoCursor, decided && !g_MenuYesNoCursor, 1);
    if (answer == LOAD_ACCEPT) {
        g_LoadGamePromptMessage = 10;
        g_MenuStartReturnStep = g_MenuCampStep + 1;
        g_MenuCampStep = 0xE;
        g_MenuStartTimer = 2;
    } else if (answer == LOAD_BACK) {
        --g_MenuCampStep;
    }
}
