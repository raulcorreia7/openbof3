#include "session_menu.h"

MATCH void Menu_SaveCheckCards(void) {
    MENU_DRAW_HEADER();
    WinDrawCueText(MENU_PROMPT_X, MENU_PROMPT_Y, g_SavePromptMessage + 0x85);
    g_SaveCardPort = 0;
    SAVE_AccessFile(0, 0, 0, 0, 0);
    const int first = g_SaveCardStatus;
    g_SaveCardPort = 1;
    SAVE_AccessFile(0, 0, 0, 0, 0);
    const unsigned ports = session_load_ports(first, g_SaveCardStatus);
    if (!ports) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 7));
        g_MenuPhaseState = 12;
        g_SaveCardPortMask = 0;
        return;
    }
    g_SaveCardFirstPort = g_SaveCardPort = (ports == 2);
    g_SaveCardSecondPort = (ports & 2) != 0;
    g_SaveCardPortMask = (u8)ports;
    g_MenuSelectValue = 4;
    ++g_MenuPhaseState;
}

MATCH void Menu_SaveChoosePort(void) {
    MENU_DRAW_HEADER();
    WinDrawCueText(MENU_PROMPT_X, MENU_PROMPT_Y, 0x98);
    SAVE_DrawPortTabs(98, 76, g_SaveCardPortMask, g_SaveCardPort, 1);
    const unsigned port = session_load_card(g_SaveCardPort, g_SaveCardFirstPort, g_SaveCardSecondPort,
                                            g_PadStates[0].pressed & (PADLup | PADLdown));
    if (port != g_SaveCardPort && (port == g_SaveCardFirstPort || port == g_SaveCardSecondPort)) {
        g_SaveCardPort = (u8)port;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 1));
    }
    if (g_PadStates[0].pressed & g_InputMasks[MENU_INPUT_CONFIRM]) {
        g_SavePromptMessage = SAVE_WAIT_SCAN;
        g_SaveNextState = g_MenuStep.state + 1;
        g_MenuStep.state = 19;
        g_MenuSelectValue = 2;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
    }
    // Port selection checks both edges. A simultaneous Cancel still exits.
    if (g_PadStates[0].pressed & g_InputMasks[MENU_INPUT_CANCEL]) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6));
        g_SaveSlotsExitFlag = 1;
        g_MenuStep.state = 6;
    }
}

_Static_assert(SAVE_WRITE_STATUS_NO_FILE == 5 && SAVE_WRITE_STATUS_WRITE_FAILED == 6 &&
    SAVE_WRITE_STATUS_FORMAT_FAILED == 7 && SAVE_WRITE_STATUS_SAVED == 8 &&
    SAVE_WRITE_STATUS_FORMATTED == 9 && SAVE_WRITE_STATUS_CREATED == 10, "Unexpected write status layout");

MATCH void Menu_SaveReportResult(void) {
    const DiaryReport report = session_diary_report(g_SaveCardStatus);
    if (report.panel == DIARY_ASK_FORMAT) {
        g_SaveCardNewResetFlag = 0;
        g_MenuYesNoCursor = 0;
    }
    MENU_DRAW_HEADER();
    UI_TextDraw(28, 22, UI_TEXT_NORMAL, TEXT_LENGTH_MAX,
                UI_MessageGetText(report.message + GAME_TEXT_MEMORY_CARD));
    switch (report.panel) {
    case DIARY_NEW_LIST: {
        unsigned i;
        SAVE_DrawPortTabs(98, 76, g_SaveCardPortMask, g_SaveCardPort, 1);
        g_SaveSlotCount = SAVE_SLOT_ROW_COUNT;
        g_SaveCardFreeBlocks = 15;
        g_MenuYesNoCursor = 0;
        g_SaveSlotFirst = 0;
        for (i = 0; i < SAVE_SLOT_ROW_COUNT; ++i) g_SaveSlots[i].bytes.card_index = GAME_NONE;
        break;
    }
    case DIARY_FINISH:
        SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 0U);
        g_SaveSlotsExitFlag = 1;
        g_SaveCompleted = 1;
        break;
    case DIARY_LIST_FULL:
        SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 0U);
        break;
    default: break;
    }
    const int saved = g_SaveCardStatus == SAVE_WRITE_STATUS_CREATED || g_SaveCardStatus == SAVE_WRITE_STATUS_SAVED;
    const LoadResponse response = session_load_response(g_PadStates[0].pressed, saved, g_MenuSelectValue);
    if (response == LOAD_COUNTDOWN) --g_MenuSelectValue;
    if (response == LOAD_COUNTDOWN || response == LOAD_HOLD) return;
    g_MenuSelectValue = 0;
    if (response == LOAD_ACKNOWLEDGE) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
    g_MenuStep.state = report.resume;
}
