#include "session_menu.h"

MATCH void Menu_CampChoiceScanCards(void) {
    Menu_DrawBackdrop();
    UI_TextDraw(70, 190, UI_TEXT_NORMAL, TEXT_LENGTH_MAX, UI_MessageGetText(0xA8));
    g_UIMessageState.flags |= FRONTEND_FLAG_CONFIRM;
    /* The card reader can suspend. Borrow the current world's state only after it returns. */
    const ChoiceView view = session_choice_begin(Menu_ScanSaveCards());
    g_TitleHasSaveFile = view.has_save;
    if (view.no_card) UI_MessageRequest(MSG_SYSTEM_NO_MEMORY_CARD);
    if (view.no_space) UI_MessageRequest(MSG_SYSTEM_MEMORY_CARD_FULL);
    g_TitleChoiceCursor = view.cursor;
    g_MenuCampStep = view.step;
}

static void session_draw_slide(void) {
    Menu_DrawBackdrop();
    WinDrawCueText(70, 190, 0xA8);
    Menu_DrawShadowBand(0xBE, g_MenuSelectValue);
    Menu_DrawTitleChoices(1);
    const ChoiceView view = session_choice_step(0, 0, 0, 0);
    g_MenuSelectValue = view.slide;
    g_TitleChoiceTopBrightness = view.top;
    g_TitleChoiceBottomBrightness = view.bottom;
    g_MenuCampStep = view.step;
}

MATCH void Menu_CampChoiceSetupSlide(void) {
    g_MenuSelectValue = 0;
    g_TitleChoiceTopBrightness = 0;
    g_TitleChoiceBottomBrightness = 0;
    session_draw_slide();
}

MATCH void Menu_CampChoiceSlideIn(void) {
    session_draw_slide();
}

MATCH void Menu_CampChoicePick(void) {
    Menu_DrawBackdrop();
    Menu_DrawTitleChoices(0);
    const u16 pressed = g_PadStates[0].pressed;
    const ChoiceView view =
        session_choice_step(g_UIMessageState.flags & FRONTEND_FLAG_CONFIRM, pressed & (PADLup | PADLdown),
                            pressed & (g_InputMasks[MENU_INPUT_CONFIRM] | PADstart), 0);
    g_TitleChoiceCursor = view.cursor;
    if (view.moved) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 1));
    g_TitleChoiceTopBrightness = view.top;
    g_TitleChoiceBottomBrightness = view.bottom;
    if (view.confirmed) {
        UI_ModeSet(UI_MODE_FADE_OUT);
        g_MenuCampStep = view.step;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 5));
    }
}

MATCH void Menu_CampChoiceEnd(void) {
    const ChoiceView view = session_choice_step(0, 0, 0, WINDOW_EFFECT_IDLE());
    if (view.finished) {
        g_MenuCampStep = 0;
        g_GameEntrySubstate = view.new_game ? MENU_CAMP_STEP_UPDATE : MENU_CAMP_STEP_UPDATE_LOAD_GAME;
    } else {
        Menu_DrawBackdrop();
        Menu_DrawTitleChoices(0);
    }
}
