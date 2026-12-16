MATCH void Menu_NameEntryPick(void) {
    Menu_DrawNameEntryScreen();
    const u16 pressed = g_PadStates[0].pressed;
    const s32 repeated = INPUT_REPEATED(pressed, (INPUT_DIRECTIONAL | PADL1 | PADL2 | PADR1 | PADR2));
    const NameButtons buttons = {
        (repeated & PADLup) != 0,
        (repeated & PADLdown) != 0,
        (repeated & PADLleft) != 0,
        (repeated & PADLright) != 0,
        (pressed & PADRdown) != 0,
        (pressed & PADRright) || (repeated & (PADR1 | PADR2)),
        (pressed & PADRleft) || (repeated & (PADL1 | PADL2)),
        (pressed & PADRup) != 0,
        (pressed & PADstart) != 0,
    };
    const NameView view = session_name_step(buttons, &g_NameEntryGrid[g_NameEntryGridPage][0][0],
                                            ARRAY_COUNT(g_NameEntryGrid[0]), ARRAY_COUNT(g_NameEntryGrid[0][0]),
                                            s_CampMenuState, g_SaveData.characters[0].name, CHARACTER_NAME_LENGTH);
    g_NameEntryGridRow = view.row;
    g_NameEntryGridCol = view.column;
    g_NameEntryCharIndex = view.slot;
    if (view.changed) s_CampMenuState[CHARACTER_NAME_LENGTH] = 0;
    if (view.movement >= 0) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, view.movement));
    if (view.selection >= 0) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, view.selection));
    if (view.quit) {
        g_MenuCampStep = 0;
        g_GameEntrySubstate = MENU_CAMP_STEP_UPDATE_CHOICE;
    }
    if (view.press_start) g_PadStates[0].pressed |= PADstart;
    if (view.edit >= 0) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, view.edit));
    if (view.confirmed) {
        UI_ModeSet(UI_MODE_FADE_OUT);
        g_MenuCampStep += 1;
    }
}
