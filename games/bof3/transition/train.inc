// SCENA00 capture, dock and railcar. The providers may suspend the scene.
// Commit their continuation only after they return.
static void train_focus_cage(void) {
    g_ScriptVarsReq.byte = 30;
    g_AreaDrawFlags = AREA_DRAW_ALL_FLAGS;
    UI_ModeSet(UI_MODE_FAST_FADE_IN);
    g_PartyPos.x.fixed = TO_COORD(47);
    g_AreaScrollTargetX = TO_COORD(47);
    g_PartyPos.y.fixed = TO_COORD(29);
    g_AreaScrollTargetCoordY.fixed = TO_COORD(29);
    Area_InitMapRenderer();
    g_PartyPos.z.fixed = TO_COORD(1408);
    Area_ScrollAdvance(1408);
    g_AreaCameraAngle.vx = -778;
    g_AreaCameraAngle.vz = 384;
    g_AreaCameraOffsetZ = 1152;
}

static void train_hoist(void) {
    u8 slot;
    Area_ScrollStartRoute(2);
    g_PartyPos.z.fixed = TO_COORD(1408);
    Area_ScrollAdvance(COORD_INT(g_PartyPos.z));
    slot = Actor_FindFreeSpawned();
    g_ScratchPad.cells.bytes[0] = slot;
    if (slot == GAME_NONE) return;
    g_SpawnedActors[slot].header.flags = ACTOR_FLAG_IN_USE;
    g_SpawnedActors[slot].type = 19;
    g_SpawnedActors[slot].camera_angle.x = -682;
    g_SpawnedActors[slot].camera_angle.y = g_AreaCameraAngle.vy;
    g_SpawnedActors[slot].camera_angle.z = 512;
    g_SpawnedActors[slot].layer = 32;
}

static void train_dispatch(enum WhelpSequence sequence) {
    WhelpDispatch frame = {0};
    WhelpUpdate update;
    frame.sequence = sequence;
    frame.phase = g_ScenarioState.sub_step;
    frame.timer = g_ScenarioState.timer;
    frame.request = g_ScriptVarsReq.byte;
    frame.strength = g_ScriptVars[2];
    frame.blocked = g_GameRequest == GAME_REQUEST_MESSAGE;
    if (sequence == WHELP_RAILCAR && (frame.phase == 0 || frame.phase == 2))
        frame.idle = !Camera_StepAngle(frame.phase == 0 ? 45 : 15, 10);
    if (sequence == WHELP_CAPTURE && frame.phase == 5) {
        frame.idle = WINDOW_EFFECT_IDLE();
        // Preserve the saved 16-bit pre-decrement at zero.
        if (frame.idle && !frame.timer) frame.timer = 1u << 16;
    }
    update = session_whelp(frame);
    if (update.rattle) {
        g_PartyActors[3].pos.x.fixed = TO_COORD(26) + COORD_HALF + (RANDOM_MASK(7) - 3) * 1024;
        g_PartyActors[3].pos.y.fixed = TO_COORD(21) + COORD_HALF + (RANDOM_MASK(7) - 3) * 1024;
    }
    switch (update.train) {
    case TRAIN_WAIT:
        break;
    case TRAIN_ROUTE:
        g_ScriptVarsReq.byte = 10;
        Scene_SetupParty(1);
        Area_ScrollStartRoute(1);
        break;
    case TRAIN_BATTLE:
        Game_BattleStartEncounter(g_Game.members[0].pos.x.fixed, g_Game.members[0].pos.y.fixed, 7);
        Game_BattleStartScripted(BATTLE_ENC_WORKER_OPERATOR);
        break;
    case TRAIN_MESSAGE:
        g_GameFlags |= 0x180;
        MESSAGE_START_WAIT(MSG_SCENA00_014);
        break;
    case TRAIN_FOCUS:
        train_focus_cage();
        break;
    case TRAIN_HOIST:
        g_ScenarioState.timer = 0;
        train_hoist();
        break;
    case TRAIN_PAN:
        g_AreaCameraOffsetZ -= 36;
        break;
    case TRAIN_MUSIC:
        SND_BGMPlay(4, 105, BGM_CUE_SHAPE_DEFAULT);
        break;
    case TRAIN_DOCK:
        Game_RequestAreaChange(AREA_ID_TITLE_INTRO, TO_COORD(4), TO_COORD(36), FACING_UP);
        g_ScenarioState.step = 0;
        break;
    case TRAIN_BREAKOUT:
        SYS_SetFlag(g_SceneFlags, 6);
        Scene_SetupParty(2);
        g_ScenarioState.step = 0;
        break;
    case TRAIN_LEAVE_DOCK:
        Game_RequestAreaChange(AREA_ID_DAUNA_MINE_ADULT, TO_COORD(15), TO_COORD(33), FACING_UP);
        SND_SEPlay(EMI_SE_ID(SND_BANK_AREA, 6));
        g_ScriptVarsReq.word = 0;
        g_ScenarioState.step = 10;
        break;
    case TRAIN_APPROACH:
        Game_RequestAreaChange(AREA_ID_DAUNA_MINE_ADULT, TO_COORD(26), TO_COORD(22), FACING_UP);
        break;
    case TRAIN_BOARD:
        g_GameFlags &= 0xff7f;
        Game_RequestAreaChange(AREA_ID_NO_TEXT_25, TO_COORD(11) + COORD_HALF, TO_COORD(90), FACING_UP);
        g_ScenarioState.step = 11;
        break;
    }
    if (update.request_delta) g_ScriptVarsReq.byte += update.request_delta;
    if (frame.strength != update.strength) g_ScriptVars[2] = update.strength;
    if (frame.timer != update.timer) g_ScenarioState.timer = update.timer;
    g_ScenarioState.sub_step = update.phase;
}

MATCH void Scene_RunWhelpCapture(void) {
    train_dispatch(WHELP_CAPTURE);
}

MATCH void Scene_BeginMineBreakout(void) {
    train_dispatch(WHELP_BREAKOUT);
}

MATCH void Scene_EnterCageDock(void) {
    train_dispatch(WHELP_DOCK);
}

MATCH void Scene_RattleTrainCage(void) {
    train_dispatch(WHELP_RAILCAR);
}
