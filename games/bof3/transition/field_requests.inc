#include "session_field_requests.h"

/* Party_CanSwitchLeader reports a byte; query it only after the earlier gates. */
static int request_can_switch_leader(void) {
    return (Party_CanSwitchLeader() & BYTE_MASK) != 0;
}

MATCH bool Game_LeaderSwitchRequest(void) {
    if (!session_field_requests_leader_switch(
            (unsigned)g_Game.party_size, (unsigned)g_Game.flags, (unsigned)g_Game.walk_flags,
            (g_PadStates[0].pressed & g_InputMasks[FIELD_INPUT_SWITCH_LEADER]) != 0,
            request_can_switch_leader))
        return 0;
    SELF(Actor)->header.mode = FIELD_TASK_MODE_LEADER_SWITCH;
    SELF(Actor)->header.step = 0;
    SELF(Actor)->vars[0] = 0;
    g_Game.walk_flags |= AREA_WALK_LEADER_SWITCH_ACTIVE;
    return 1;
}

MATCH bool Game_MenuRequestField(void) {
    if (!session_field_requests_menu((g_PadStates[0].pressed & g_InputMasks[FIELD_INPUT_MENU]) != 0,
                                     (unsigned)g_Game.flags))
        return 0;
    SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 5));
    g_Game.walk_flags |= AREA_WALK_MENU_ACTIVE;
    Actor_RequestRoute(SELF(Actor)->direction);
    SELF(Actor)->header.mode = FIELD_TASK_MODE_MENU;
    SELF(Actor)->header.step = 0;
    return 1;
}

MATCH static s32 Game_CanAcceptFieldRequest(void) {
    unsigned party_size;
    unsigned second_mode;
    unsigned third_mode;

    party_size = (unsigned)g_Game.party_size;
    second_mode = party_size > 1u ? (unsigned)g_Game.members[1].header.mode : 0u;
    third_mode = party_size > 2u ? (unsigned)g_Game.members[2].header.mode : 0u;
    return session_field_requests_can_accept((unsigned)g_Game.flags, (unsigned)g_Game.walk_flags,
                                             party_size, second_mode, third_mode)
               ? 1
               : 0;
}

MATCH bool Game_CameraLookRequest(void) {
    if (!session_field_requests_camera_look((g_Game.input & g_InputMasks[FIELD_INPUT_VIEW]) != 0,
                                            (unsigned)g_Game.flags))
        return 0;
    g_GameRequest = GAME_REQUEST_CAMERA_LOOK;
    Actor_RequestRoute(SELF(Actor)->direction);
    SELF(Actor)->header.mode = 1;
    ACTOR_CLEAR_STEP();
    return 1;
}

MATCH bool Game_SceneCameraRequest(void) {
    if (!session_field_requests_scene_camera((g_PadStates[0].pressed & PADstart) != 0,
                                             (unsigned)g_Game.flags,
                                             (unsigned)g_GameRequestFlags))
        return 0;
    Actor_RequestRoute(SELF(Actor)->direction);
    g_GameRequest = GAME_REQUEST_SCENE_CAMERA;
    SELF(Actor)->header.mode = 0xE;
    SELF(Actor)->header.step = 0;
    return 1;
}
