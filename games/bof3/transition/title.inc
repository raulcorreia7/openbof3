/* The game world chooses the next action. Effects run on the game thread after
 * the callback returns, so a disc wait never suspends a borrowed world. */
extern void session_title_reset(void);
extern void session_title_commit(u16 phase, u32 timer);
extern Callback session_title_step(int enabled, int start, int ready, int window_idle, int main_idle, int prompt_open,
                                   int mural_complete, int action, u16* phase, u32* timer);

void session_title_load(void) {
    Title_Begin();
}

void session_title_prompt(void) {
    g_UITitleFadePhase = 3u;
    g_UITitleChoicePhase = 1u;
}

void session_title_fade(void) {
    UI_ModeSet(UI_MODE_FADE_OUT);
    Title_StartSelectionEffect();
}

void session_title_watch(void) {
    g_UITitleFadePhase = 0u;
    g_UITitleChoicePhase = 0u;
    g_UITitleInputGate = 0u;
    Title_StopSelectionEffect();
    SND_SetBankLayout(0u);
    Actor_ClearAll();
    g_SaveData.play_clock.thirtieths = 0u;
    g_SaveData.play_clock.seconds = 0u;
    g_SaveData.play_clock.minutes = 0u;
    g_SaveData.play_clock.hours = 0u;
    g_AreaDrawFlags = 0u;
    Scene_Start(SCENARIO_TITLE);
    SYS_ThreadRegister(0, Game_UpdateMain);
}

void session_title_draw(void) {
    Title_DrawChoicePrompt();
}

void session_title_end(void) {
    g_ScenarioState.step = 1u;
    UI_ModeSet(UI_MODE_SLOW_FADE_OUT);
    SND_BGMFadeOut(g_SaveData.snd_bgm_id, g_SndBGMCueLevel, BGM_CUE_SHAPE_DEFAULT);
}

void session_title_clear(void) {
    g_SaveData.emi_loaded_character_index = GAME_NONE;
}

void session_title_leave(void) {
    Title_StopSelectionEffect();
    SND_SetBankLayout(0u);
    SYS_ThreadRegister(0, Game_UpdateCampMenu);
    SYS_ThreadExit();
}

void session_title_select(void) {
    session_title_fade();
    SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 5));
    g_UITitleInputGate = 0u;
}

static void session_title_dispatch(void) {
    u16 phase;
    u32 timer;
    Callback effect = session_title_step(
        g_UITitleInputGate != 0u, (g_PadStates[0].pressed & INPUT_START) != 0u, EMI_IsReady(), WINDOW_EFFECT_IDLE(),
        g_SysThreads[0].state == 0u,
        (g_SysThreads[1].tail.title_screen.popup.request & WIN_POPUP_PENDING_MASK) == WIN_POPUP_PENDING_OPEN,
        LOBU(g_UITitleFadePhase) == 2u, (g_PadStates[0].pressed & INPUT_ACTION_BUTTONS) != 0u, &phase, &timer);

    if (effect) effect();
    /* Keep observers synchronized after the disc load or other yielding effect. */
    session_title_commit(phase, timer);
    g_UITitleState = phase;
    /* This field is only an observer. The world retains the full countdown. */
    g_UITitleTimer = (u16)(timer > HALF_MASK ? HALF_MASK : timer);
    if (effect == session_title_end) Title_DrawChoicePrompt();
    if (effect == session_title_select && WINDOW_EFFECT_IDLE()) session_title_leave();
}
