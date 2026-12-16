#include "session_pace.h"
#include "session_arrival.h"

enum { ARRIVAL_EDGE_EXIT = 2, ARRIVAL_FORCED_WALK = 0x20, ARRIVAL_MAP_SCRIPT = 0x2000 };

static int arrival_floor(int follower, u8 pace) {
    const struct ArrivalLanding start = session_arrival_land(
        follower, g_GameRequestFlags & AREA_LOAD_FLAG_WORLD_MAP, pace == 4, SELF(Actor)->option_flags);
    if (!follower) SELF(Actor)->option_flags = (u8)start.streak;
    if (start.regenerate) Party_RegenHPByEquipment();
    Party_TickConfusion();
    if (start.poison) Party_TickPoison();
    Party_FloorDamageUpdate();
    return (Party_TestFloorDamageHeavy(0) & BYTE_MASK) || (Party_TestFloorDamageMedium(0) & BYTE_MASK) ||
           (Party_StartCellWalk() & BYTE_MASK);
}

MATCH void Area_UpdateIdleActor(void) {
    Actor* actor;
    if (arrival_floor(1, 0)) return;
    Actor_ClearVelocity();
    g_Game.current->u.field.counter.value = 3;
    Party_FollowerWalk();
    actor = SELF(Actor);
    if (session_arrival_rest(actor->vel.x || actor->vel.y, actor->header.mode == 1)) actor->header.step = 0;
}

static u8 arrival_cell(void) {
    const Actor* actor = SELF(Actor);
    return (u8)Area_CellGetCode(COORD_INT(actor->pos.x), COORD_INT(actor->pos.y));
}

static void arrival_link(void) {
    const Actor* actor = SELF(Actor);
    Area_RequestLinkAtCell(COORD_INT(actor->pos.x), COORD_INT(actor->pos.y));
}

static int arrival_gate(void) { return arrival_cell() == 0xAF; }
static int arrival_scripted(void) { return g_Game.walk_flags & ARRIVAL_MAP_SCRIPT; }
static void arrival_stage_link(void) {
    if (arrival_cell() == 0xC0) arrival_link();
}

static int arrival_border(void) {
    const Actor* actor = SELF(Actor);
    if (!(g_GameRequestFlags & ARRIVAL_EDGE_EXIT) || actor->direction >= FACING_COUNT) return 0;
    const unsigned speed = actor->voice_flags.scene_flag;
    const unsigned x = actor->pos.x.fixed + g_FacingStepOffsets[actor->direction].x * speed;
    const unsigned y = actor->pos.y.fixed + g_FacingStepOffsets[actor->direction].y * speed;
    return x == TO_COORD(2) || y == TO_COORD(2) ||
           x == ((g_AreaMapBundle.width - 3u) << 16) || y == ((g_AreaMapBundle.height - 3u) << 16);
}

static int arrival_linked(void) {
    const Actor* actor = SELF(Actor);
    return Game_TestMapCells(actor->pos.x.fixed, actor->pos.y.fixed, actor->voice_flags.scene_flag, 0xA7, 0U) & BYTE_MASK;
}

static int arrival_inside(void) {
    const Actor* actor = SELF(Actor);
    return Area_CellTestCorners(actor->pos.x.fixed, actor->pos.y.fixed, actor->voice_flags.scene_flag, 0xA6, 0U) & BYTE_MASK;
}

static int arrival_forced(void) { return g_AreaWalkFlags & ARRIVAL_FORCED_WALK; }

static void arrival_complete(u8 pace) {
    session_steps_set(session_steps() + session_arrival_distance(SELF(Actor)->direction));
    (void)HOOK_EVENT(HOOK_FIELD_STEP, (s16)session_steps());
    Actor_ClearVelocity();
    g_AreaCameraSpeed = 0;
    g_AreaCameraHeightDelta = 0;
    if (session_arrival_encounter(g_GameRequestFlags & AREA_LOAD_FLAG_WORLD_MAP, arrival_forced(),
                                  g_AreaWalkFlags & AREA_WALK_ENTRY_PENDING) &&
        (Area_EncounterCanStart() & BYTE_MASK)) {
        g_Game.current->u.field.counter.unsigned_value = 3;
        Script_Request(SELF(Actor)->direction);
        g_AreaWalkFlags |= AREA_WALK_TRANSITION;
        SELF(Actor)->header.mode = 5;
        ACTOR_CLEAR_STEP();
        return;
    }

    g_Game.current->u.field.counter.unsigned_value = 3;
    if (Game_RequestRockKick(pace) & BYTE_MASK) return;
    if (Area_TestStepHooks(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed)) {
        Actor_RequestRoute(SELF(Actor)->direction);
    } else {
        Party_TickPoison();
        if (session_arrival_continue(GAME_SCRIPT_ACTIVE(), g_AreaWalkFlags & AREA_WALK_ENTRY_PENDING,
                                     g_Game.input & (g_InputMasks[FIELD_INPUT_INTERACT] | INPUT_DIRECTIONAL))) {
            Party_LeaderWalk();
            return;
        }
        Actor_RequestRoute(SELF(Actor)->direction);
        g_Game.current->u.field.mode.unsigned_value = 0;
    }
    SELF(Actor)->header.step = 1;
}

MATCH void Actor_EndFieldStep(void) {
    // Rock kick uses the original walk pace even if a floor or script hook changes it.
    const u8 pace = g_Game.current->u.field.counter.unsigned_value;
    if (arrival_floor(0, pace)) return;
    if (Party_StartFallThrough() & BYTE_MASK) {
        Area_CellSetPalette(COORD_INT(SELF(Actor)->pos.x), COORD_INT(SELF(Actor)->pos.y));
        return;
    }

    const struct ArrivalProbes probes = {arrival_gate, arrival_scripted, arrival_stage_link, arrival_border,
                                         arrival_linked, arrival_inside, arrival_forced};
    switch (session_arrival_route(g_GameRequestFlags & AREA_LOAD_FLAG_WORLD_MAP, probes)) {
    case ARRIVE_GATE:
        Actor_RequestRoute(SELF(Actor)->direction);
        Game_RequestAreaChange(g_GameEntryAreaId, g_GameEntryPosX, g_GameEntryPosY, g_GameEntryFacing);
        g_GameEntryMode = UI_MODE_FADE_OUT;
        g_GameRequestType = 0xC;
        return;
    case ARRIVE_SCRIPT:
        g_Game.flags |= GAME_FLAG_SCRIPT_ACTIVE;
        Actor_RequestRoute(SELF(Actor)->direction);
        break;
    case ARRIVE_BORDER:
        Script_Request(SELF(Actor)->direction);
        Game_RequestAreaChange(g_GameLastAreaId, g_GameLastX, g_GameLastY, FACING_DOWN_RIGHT);
        break;
    case ARRIVE_LINK:
        arrival_link();
        g_GameRequest = GAME_REQUEST_AREA_CHANGE;
        Script_Request(SELF(Actor)->direction);
        break;
    case ARRIVE_RETURN:
        Script_Request(SELF(Actor)->direction);
        g_SaveData.return_point.pending = 0;
        Game_RequestAreaChange(g_SaveData.return_point.area_id, g_SaveData.return_point.x,
                               g_SaveData.return_point.y, FACING_DOWN_RIGHT);
        return;
    case ARRIVE_FORCED:
        g_Game.walk_flags ^= ARRIVAL_FORCED_WALK;
        Area_RunWalk();
        --SELF(Actor)->timer;
        field_begin_walk();
        SELF(Actor)->header.step = 2;
        return;
    default:
        arrival_complete(pace);
        return;
    }
    SELF(Actor)->header.step = 1;
}
