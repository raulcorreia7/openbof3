#include "session_cedar.h"
#ifndef HOOK_VALUE
#include "hooks/mods.h"
#endif

static CedarUpdate road_read(enum CedarStage stage) {
    CedarInput input = {0};
    input.stage = stage;
    input.phase = g_ScenarioState.sub_step;
    input.request = g_ScriptVars[0];
    input.route = g_ScriptVars[1];
    input.signal = g_ScriptVars[2];
    if (stage == CEDAR_PLATE) {
        input.rei_leads = g_Game.members[0].chr.character_id == CHAR_ID_REI;
        input.message = g_GameRequest == GAME_REQUEST_MESSAGE;
    } else if (stage == CEDAR_AMBUSH_INPUT) {
        input.pressed = g_PadStates[0].pressed != 0;
    } else if (stage == CEDAR_AMBUSH) {
        input.moving = g_AreaCameraMoving;
        input.next_tick = (u8)(g_ScriptVars[3] + 1);
        if (input.phase == 21) {
            const unsigned actor = g_ScriptVars[3];
            input.actor_busy = actor < ACTOR_SLOT_COUNT && g_SpawnedActors[actor].header.flags != 0;
        }
    }
    return session_cedar(input);
}

static void road_shot(CedarUpdate plan) {
    if (plan.cue == CEDAR_LAST_SHOT) {
        SND_SeqStop(0, 1);
        SND_BGMPlay(0x13, BGM_CUE_LEVEL_DEFAULT, BGM_CUE_SHAPE_DEFAULT);
    }
    const u8 slot = Actor_FindFreeSpawned();
    g_ScratchPad.cells.bytes[0] = slot;
    if (slot >= ACTOR_SLOT_COUNT) return;
    g_SpawnedActors[slot].header.flags = ACTOR_FLAG_IN_USE;
    g_SpawnedActors[slot].type = 0x13;
    g_SpawnedActors[slot].camera_angle.x = plan.pitch;
    g_SpawnedActors[slot].camera_angle.y = g_AreaCameraAngle.vy;
    g_SpawnedActors[slot].camera_angle.z = plan.roll;
    g_SpawnedActors[slot].layer = 0x14;
    g_ScenarioState.sub_step = road_read(CEDAR_AMBUSH_SPAWNED).phase;
    if (plan.cue == CEDAR_LAST_SHOT) g_ScriptVars[3] = slot;
}

MATCH void Scene_RunYraallAmbush(void) {
    CedarUpdate plan = road_read(CEDAR_AMBUSH);
    switch (plan.cue) {
    case CEDAR_AMBUSH_START:
        Area_ScrollStartRoute(0);
        Scene_SetupParty(0);
        break;
    case CEDAR_LIFT:
    case CEDAR_SETTLE:
        g_AreaCameraRefreshCount = 2;
        g_AreaCameraOffsetZ = plan.cue == CEDAR_LIFT ? g_AreaCameraOffsetZ + plan.offset : plan.offset;
        g_ScriptVars[3] = plan.tick;
        break;
    case CEDAR_PROMPT:
        UI_CursorDraw(210, 60, 0);
        plan = road_read(CEDAR_AMBUSH_INPUT);
        if (plan.cue != CEDAR_SIGNAL) return;
        g_ScriptVars[0] = plan.request;
        break;
    case CEDAR_SIGNAL:
        g_ScriptVars[0] = plan.request;
        break;
    case CEDAR_AMBUSH_READY:
        SYS_SetFlag(g_SceneFlags, 2);
        Game_ClearScriptActive();
        SCENARIO_RETURN_TO_START();
        return;
    case CEDAR_ROAD_PARTY:
        Scene_SetupParty(1);
        Area_ScrollStartRoute(5);
        break;
    case CEDAR_TRACK:
    case CEDAR_FIRST_SHOT:
        g_AreaScrollTargetX = TO_COORD(plan.x);
        g_AreaCameraSpeed = plan.speed;
        g_ScenarioState.sub_step = plan.phase;
        g_AreaScrollTargetY = g_Game.members[0].pos.y.fixed;
        if (plan.cue == CEDAR_FIRST_SHOT) road_shot(plan);
        return;
    case CEDAR_SHOT:
    case CEDAR_LAST_SHOT:
        road_shot(plan);
        return;
    case CEDAR_THEME:
        SND_BGMPlay(0x14, BGM_CUE_LEVEL_DEFAULT, BGM_CUE_SHAPE_DEFAULT);
        break;
    case CEDAR_LOCK:
        g_ScriptVars[3] = 0;
        g_ScriptVars[0] = plan.request;
        g_ScenarioState.sub_step = plan.phase;
        g_GameFlags |= GAME_FLAG_SCROLL_LOCK;
        return;
    case CEDAR_AMBUSH_END:
        SYS_SetFlag(g_SceneFlags, 3);
        g_GameFlags ^= GAME_FLAG_SCROLL_LOCK;
        Game_ClearScriptActive();
        SCRIPT_VARS_CLEAR_EXCEPT_CHOICE();
        SCENARIO_RETURN_TO_START();
        return;
    default: return;
    }
    g_ScenarioState.sub_step = plan.phase;
}

MATCH void Scene_BunyanPlateRun(void) {
    const CedarUpdate plan = road_read(CEDAR_PLATE);
    switch (plan.cue) {
    case CEDAR_LOCKED:
        SCENARIO_MESSAGE_WAIT(MSG_SCENA01_007, plan.phase);
        break;
    case CEDAR_PICK_LOCK:
        Scene_SetupParty(0);
        SCENARIO_MESSAGE_WAIT(MSG_SCENA01_008, plan.phase);
        break;
    case CEDAR_RETURN:
        SCRIPT_VARS_CLEAR_ALL();
        Game_ClearScriptActive();
        SCENARIO_RETURN_TO_START();
        break;
    case CEDAR_UNLOCK:
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 3));
        g_ScenarioState.sub_step = plan.phase;
        g_GameFlags |= 0x1E;
        break;
    case CEDAR_ENTER_HUT:
        Game_SetScriptActive();
        g_ScenarioState.sub_step = plan.phase;
        Game_RequestAreaChange(AREA_ID_CEDAR_WOODS_BUNYAN_BEFORE_NUE, TO_COORD(plan.x), TO_COORD(plan.y),
                               AREA_ENTRY_MAP_LOADING | FACING_UP);
        g_GamePrevSelection = 11;
        break;
    case CEDAR_INSIDE:
        g_ScriptVars[0] = plan.request;
        Area_ScrollStartRoute(0);
        g_ScenarioState.sub_step = plan.phase;
        break;
    case CEDAR_AWARD:
        SYS_SetFlag(g_SceneFlags, 4);
        g_ScriptVars[1] = plan.route;
        SCENARIO_RETURN_TO_START();
        g_ScriptVars[2] = plan.signal;
        Game_ClearScriptActive();
        g_GameFlags ^= GAME_FLAG_SCROLL_LOCK;
        g_GameFlags |= 0x80;
        Item_Add(ITEM_CATEGORY_ITEM, ITEM_PLATE,
                 HOOK_VALUE(HOOK_REWARD_ITEM_COUNT, plan.plates, SOURCE_EVENT, ITEM_CATEGORY_ITEM, ITEM_PLATE), 0);
        break;
    default: break;
    }
}
