#include "session_rock_collision.h"

static int rock_find_actor(void* context, int x, int y, int reach) {
    (void)context;
    return (int)Actor_FindInRange(x, y, reach);
}

static void rock_signal_actor(void* context, int slot) {
    (void)context;
    if ((unsigned)slot >= ACTOR_COUNT + PARTY_ACTOR_COUNT) return;
    g_Actors[slot].interaction_flags |= ACTOR_INTERACTION_PENDING;
}

static int rock_find_party(void* context, int x, int y, int reach) {
    (void)context;
    return (int)Game_FindPartyMemberAt(x, y, reach);
}

static void rock_signal_party(void* context, int slot) {
    (void)context;
    if ((unsigned)slot >= PARTY_SLOT_COUNT) return;
    g_Game.members[slot].header.step = 1;
}

static void rock_set_mode_end(void* context) {
    (void)context;
    SELF(Actor)->header.mode = ACTOR_ROCK_MODE_END;
}

static void rock_anim_step_loop(void* context) {
    (void)context;
    Script_AnimStepLoop();
}

static void rock_set_draw_mode(void* context) {
    (void)context;
    Area_SetDrawMode();
}

static int rock_grid(void* context, int cell_x, int cell_y) {
    (void)context;
    return (int)AREA_MAP_GRID_ROW((s16)cell_y)[(s16)cell_x];
}

static int rock_height_sample(void* context, int x, int y) {
    (void)context;
    return (int)Area_HeightSample(x, y);
}

static int rock_cell_code(void* context, int cell_x, int cell_y) {
    (void)context;
    return (int)Area_CellGetCode(cell_x, cell_y);
}

static int rock_height_probe(void* context, int x, int y, unsigned direction) {
    (void)context;
    Area_HeightGet(x, y, (u8)direction);
    return g_ScratchPad.cells.bytes[0] != 0;
}

static struct RockPointQuery rock_point_query(s32 x, s32 y) {
    struct RockPointQuery query;
    Actor* actor;

    actor = SELF(Actor);
    query.x = x;
    query.y = y;
    query.actor_z = (short)COORD_INT(actor->pos.z);
    query.velocity_x = actor->vel.x;
    query.velocity_y = actor->vel.y;
    query.direction = (unsigned char)actor->direction;
    query.height_probe = rock_height_probe;
    query.grid = rock_grid;
    query.height_sample = rock_height_sample;
    query.cell_code = rock_cell_code;
    return query;
}

MATCH static bool Actor_RockHit(void) {
    struct RockHitQuery query;
    Actor* actor;

    actor = SELF(Actor);
    query.x = actor->pos.x.fixed;
    query.y = actor->pos.y.fixed;
    query.find_actor = rock_find_actor;
    query.signal_actor = rock_signal_actor;
    query.find_party = rock_find_party;
    query.signal_party = rock_signal_party;
    query.set_mode_end = rock_set_mode_end;
    query.anim_step_loop = rock_anim_step_loop;
    query.set_draw_mode = rock_set_draw_mode;
    return session_rock_hit(query) != 0;
}

MATCH static s32 Actor_RockIsBlockedAhead(void) {
    struct RockAheadQuery query;
    Actor* actor;

    actor = SELF(Actor);
    query.point = rock_point_query(actor->pos.x.fixed, actor->pos.y.fixed);
    query.step_x = g_FacingStepOffsets[actor->direction].x;
    query.step_y = g_FacingStepOffsets[actor->direction].y;
    return (s32)session_rock_blocked_ahead(query);
}

MATCH s32 Actor_RockIsBlockedAtEdge(void) {
    Actor* actor;
    struct RockPointQuery query;

    actor = SELF(Actor);
    query = rock_point_query(actor->pos.x.fixed, actor->pos.y.fixed);
    return (s32)session_rock_blocked_at_edge(query);
}

MATCH static s32 Actor_RockIsPointBlocked(s32 x, s32 y) {
    struct RockPointQuery query;

    query = rock_point_query(x, y);
    return (s32)session_rock_point_blocked(query);
}

MATCH s32 Actor_RockIsCellBlocked(s32 raw_x, s32 raw_y) {
    struct RockCellQuery query;
    Actor* actor;

    actor = SELF(Actor);
    query.raw_x = raw_x;
    query.raw_y = raw_y;
    query.actor_z = (short)COORD_INT(actor->pos.z);
    query.grid = rock_grid;
    query.height_sample = rock_height_sample;
    query.cell_code = rock_cell_code;
    return (s32)session_rock_cell_blocked(query);
}

MATCH static u8 Actor_ProjectileTestHit(void) {
    struct RockProjectileQuery query;
    Actor* actor;

    actor = SELF(Actor);
    query.x = actor->pos.x.fixed;
    query.y = actor->pos.y.fixed;
    query.leader_z = (short)COORD_INT(g_Game.members[0].pos.z);
    query.find_actor = rock_find_actor;
    query.signal_actor = rock_signal_actor;
    query.height_sample = rock_height_sample;
    query.cell_code = rock_cell_code;
    return (u8)session_rock_projectile_hit(query);
}
