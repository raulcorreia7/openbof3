#include "session_diary.h"

MATCH void Menu_SaveChooseSlot(void) {
    MENU_DRAW_HEADER();
    WinDrawCueText(MENU_PROMPT_X, MENU_PROMPT_Y, 0x9D);
    SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 1);
    const s32 repeated = INPUT_GetRepeatedButtons(g_PadStates[0].pressed & (PADLup | PADLdown));
    const unsigned count = g_SaveSlotCount + (g_SaveCardFreeBlocks != 0 && g_SaveSlotCount < DIARY_SLOT_CAPACITY);
    if (!count || count > DIARY_SLOT_CAPACITY || g_SaveSlotFirst >= count) return;
    const unsigned next = session_diary_slot(g_SaveSlotFirst, count, repeated & PADLup, repeated & PADLdown);
    if (next >= count) return;
    if (next != g_SaveSlotFirst) {
        g_SaveSlotFirst = (u8)next;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 1));
    }

    // Sound hooks can change the active cursor before the slot is inspected.
    const u16 pressed = g_PadStates[0].pressed;
    const int confirm = pressed & g_InputMasks[MENU_INPUT_CONFIRM];
    if (confirm) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
    if (g_SaveSlotFirst >= count) return;
    const int occupied = g_SaveSlots[g_SaveSlotFirst].bytes.card_index != GAME_NONE;
    const DiaryAction action = session_diary_select(confirm, pressed & g_InputMasks[MENU_INPUT_CANCEL], occupied,
                                                    g_SaveCardFreeBlocks);
    switch (action) {
    case DIARY_CREATE:
    case DIARY_OVERWRITE:
        g_MenuYesNoCursor = 0;
        g_MenuPhaseState = action == DIARY_OVERWRITE ? g_MenuPhaseState + 1 : 0xD;
        break;
    case DIARY_FULL:
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 7));
        g_MenuPhaseState = 0xC;
        g_SaveCardStatus = CARD_EVENT_CAPACITY;
        break;
    case DIARY_LEAVE:
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6));
        g_MenuPhaseState = 0xB;
        break;
    case DIARY_WAIT: break;
    }
}

static void diary_confirm(int create) {
    if (create) g_SaveSlotCount = DIARY_SLOT_CAPACITY;
    MENU_DRAW_HEADER();
    WinDrawCueText(MENU_PROMPT_X, MENU_PROMPT_Y, create ? 0x90 : 0x9F);
    SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 0);
    WinDrawCueText(MENU_PROMPT_X, MENU_PROMPT_Y, 0xF);
    UI_CursorDraw((u16)(((31 - (g_MenuYesNoCursor * 4)) * 8) + 27), 24, 0);
    const u16 pressed = g_PadStates[0].pressed;
    const DiaryAnswer answer = session_diary_answer(g_MenuYesNoCursor, pressed & g_InputMasks[MENU_INPUT_CONFIRM],
        pressed & g_InputMasks[MENU_INPUT_CANCEL], pressed & (PADLright | PADLleft));
    if (answer == DIARY_PENDING) return;
    if (answer == DIARY_TOGGLE) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 1));
        g_MenuYesNoCursor ^= 1;
        return;
    }
    // The shared yes/no control and the Diary state each play a sound.
    if (answer == DIARY_WRITE) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
        g_SaveNextState = g_MenuPhaseState + 1;
        g_SavePromptMessage = create ? SAVE_WAIT_CREATE : SAVE_WAIT_OVERWRITE;
        g_MenuPhaseState = 0x13;
        g_MenuSelectValue = 2;
    } else {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6));
        if (answer == DIARY_CANCEL) g_MenuYesNoCursor = 0;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6));
        g_MenuPhaseState -= create ? 5 : 1;
    }
}

MATCH void Menu_SaveConfirmCreate(void) {
    diary_confirm(1);
}

MATCH void Menu_SaveConfirmOverwrite(void) {
    diary_confirm(0);
}
