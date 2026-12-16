#include "session_diary.h"

#include <limits.h>
#include <string.h>

// A card operation can yield. Resolve the world rules again at each boundary.
static DiaryPlan diary_next(DiaryStage stage, int create, int success) {
    return session_diary_write(stage, create, success, g_SaveCardStatus == CARD_EVENT_ERROR, g_SaveCardFreeBlocks);
}

static DiaryPlan diary_store(int create) {
    char filename[sizeof(g_UITextFormatBuffer)];
    SAVE_AccessFile(0, 0, 0, 0, 0);
    DiaryPlan plan = diary_next(DIARY_CHECKED, create, g_SaveCardStatus == CARD_EVENT_OK);
    if (plan.next != DIARY_PREPARE) return plan;

    TEXT_Format(g_UITextFormatBuffer, g_SaveCardFileNameFormat, g_SaveSlotFirst);
    char* name = (char*)g_UITextFormatBuffer;
    if (create) {
        TEXT_Format(g_UITextFormatBuffer, g_SaveSlotTitleFormat, g_SaveData.play_clock.hours,
                    g_SaveData.play_clock.minutes, g_SaveData.play_clock.seconds);
        TEXT_Format(g_UITextFormatBuffer, g_SaveCardFileNameFormat, g_SaveSlotFirst);
        // SAVE_BuildSlotImage reuses the text buffer for the card header.
        memcpy(filename, name, sizeof(filename));
        filename[sizeof(filename) - 1] = 0;
        name = filename;
    }
    const s8 opened = SAVE_AccessFile(1, name, create ? 0x200 : 1, create ? 0 : 1, 0);
    plan = diary_next(DIARY_PREPARED, create, opened != -1);
    if (plan.next != DIARY_BUILD) return plan;
    if (!create) TEXT_Format(g_UITextFormatBuffer, g_SaveCardFileNameFormat, g_SaveSlotFirst);
    g_SaveSlotDisplayNumber = g_SaveSlotFirst + 1;
    SAVE_BuildSlotImage();
    plan = diary_next(DIARY_BUILT, create, 1);
    if (plan.next != DIARY_STORE) return plan;
    if (plan.consume_block && g_SaveCardFreeBlocks) {
        --g_SaveCardFreeBlocks;
        ++g_SaveFileCount;
    }
    if (!create) TEXT_Format(g_UITextFormatBuffer, g_SaveCardFileNameFormat, g_SaveSlotFirst);
    const s8 stored = SAVE_AccessFile(1, name, 2, SAVE_FILE_SIZE, 0);
    return diary_next(DIARY_STORED, create, stored != -1);
}

static void diary_write(int create) {
    if (create) g_SaveSlotCount = DIARY_SLOT_CAPACITY;
    if (create) {
        MENU_DRAW_HEADER();
    } else {
        Menu_DrawHeaderBar(MENU_HEADER_X, MENU_HEADER_Y, MENU_HEADER_WIDTH, MENU_HEADER_HEIGHT, g_SaveData.window_style);
    }
    WinDrawCueText(MENU_PROMPT_X, MENU_PROMPT_Y, g_SavePromptMessage + 0x85);
    SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 0);
    const DiaryPlan plan = diary_store(create);
    if (plan.next == DIARY_DONE) {
        if (!create) Menu_SaveCopySlotRow(g_SaveSlotFirst, (u8*)&g_SaveData);
        g_SaveCardStatus = create ? SAVE_WRITE_STATUS_CREATED : SAVE_WRITE_STATUS_SAVED;
        g_MenuStep.state = 0xC;
        g_MenuSelectValue = plan.notice_ticks > UCHAR_MAX ? UCHAR_MAX : (u8)plan.notice_ticks;
        g_SaveSlotCursor = 2;
        return;
    }
    if (plan.next == DIARY_FAILED) {
        if (plan.write_error) g_SaveCardStatus = SAVE_WRITE_STATUS_WRITE_FAILED;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 7));
    }
    g_MenuStep.state = 0xC;
}

MATCH void Menu_SaveCreateSlot(void) {
    diary_write(1);
}

MATCH void Menu_SaveOverwriteSlot(void) {
    diary_write(0);
}
