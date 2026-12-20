#include "session_actor_effects.h"

unsigned toss_leader_facing(void) { return g_Game.members[0].facing; }

void toss_set_direction(unsigned direction) { SELF(Actor)->direction = (u8)direction; }
void toss_select_scene(unsigned record) { Area_SceneSelectRecord((s32)record); }
void toss_set_scale_flag(unsigned flag) { SELF(Actor)->scale_flag = (u8)flag; }
void toss_set_active_flags(unsigned flags) { SELF(Actor)->active_flags = (u8)flags; }
void toss_set_mirror(unsigned mirror) { SELF(Actor)->mirror = (u8)mirror; }
void toss_select_script(unsigned script) { Script_Select((u8)script); }

struct TossPosition toss_source_position(void) {
    Actor* actor;
    struct TossPosition position;

    actor = SELF(Actor);
    position.x = g_Actors[actor->vars[3]].pos.x.fixed;
    position.y = g_Actors[actor->vars[3]].pos.y.fixed;
    position.z = g_Actors[actor->vars[3]].pos.z.fixed;
    return position;
}

void toss_set_position_x(int value) { SELF(Actor)->pos.x.fixed = (s32)value; }
void toss_set_position_y(int value) { SELF(Actor)->pos.y.fixed = (s32)value; }
void toss_set_tint_flags(unsigned flags) { SELF(Actor)->tint.rgb.flags = (u8)flags; }
void toss_set_position_z(int value) { SELF(Actor)->pos.z.fixed = (s32)value; }
void toss_set_tint_rgb(unsigned r, unsigned g, unsigned b) {
    Actor* actor;

    actor = SELF(Actor);
    actor->tint.rgb.b = (u8)b;
    actor->tint.rgb.g = (u8)g;
    actor->tint.rgb.r = (u8)r;
}

void toss_move_route(unsigned move_mode, unsigned flags, unsigned direction) {
    ScriptState request = {0};

    request.move_mode = (u8)move_mode;
    request.flags = (u8)flags;
    Area_MoveActorRoute(&request, (s32)direction);
}

void toss_launch(void) { Actor_TossLaunch(); }

struct TossLaunchState toss_launch_state(void) {
    struct TossLaunchState state;
    Actor* work;

    state.floor = (s16)Area_HeightSample(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed);
    work = SELF(Actor);
    state.x = work->pos.x.fixed;
    state.y = work->pos.y.fixed;
    state.z = work->pos.z.fixed;
    state.vx = work->vel.x;
    state.vy = work->vel.y;
    state.vz = work->vel.z;
    state.gravity = work->gravity;
    state.mode = work->header.mode;
    state.step = work->header.step;
    state.offscreen = (work->header.flags & ACTOR_FLAG_OFFSCREEN) != 0;
    return state;
}

void toss_load_arc(int vz, int gravity, unsigned mode) {
    Actor* work;

    work = SELF(Actor);
    work->vel.z = (s32)vz;
    work->gravity = (s32)gravity;
    work->header.mode = (u8)mode;
}

void toss_set_position(int x, int y, int z) {
    SELF(Actor)->pos.x.fixed = (s32)x;
    SELF(Actor)->pos.y.fixed = (s32)y;
    SELF(Actor)->pos.z.fixed = (s32)z;
}

void toss_set_vertical_speed(int vz) { SELF(Actor)->vel.z = (s32)vz; }
void toss_anim_loop(void) { Script_AnimStepLoop(); }
void toss_set_draw_mode(void) { Area_SetDrawMode(); }

struct TossFallState toss_fall_state(void) {
    struct TossFallState state;
    s16 dist;
    s16 counter;

    dist = Area_HeightSample(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed);
    counter = COORD_INT(SELF(Actor)->pos.z);
    state.counter = counter;
    state.floor = dist;
    state.mode = SELF(Actor)->header.mode;
    state.offscreen = (SELF(Actor)->header.flags & ACTOR_FLAG_OFFSCREEN) != 0;
    return state;
}

void toss_set_mode(unsigned mode) { SELF(Actor)->header.mode = (u8)mode; }
void toss_play_fall_sound(void) { SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6)); }

struct TossMotion toss_motion(void) {
    struct TossMotion motion;

    motion.z = SELF(Actor)->pos.z.fixed;
    motion.vz = SELF(Actor)->vel.z;
    motion.gravity = SELF(Actor)->gravity;
    return motion;
}

unsigned anim_once_script_section(void) { return SELF(Actor)->script_section; }
void anim_once_select_scene(unsigned record) { Area_SceneSelectRecord((s32)record); }
void anim_once_set_scale_flag(unsigned flag) { SELF(Actor)->scale_flag = (u8)flag; }
void anim_once_set_active_flags(unsigned flags) { SELF(Actor)->active_flags = (u8)flags; }
unsigned anim_once_action_byte(void) { return SELF(Actor)->vars[3]; }
void anim_once_set_mirror(unsigned mirror) { SELF(Actor)->mirror = (u8)mirror; }
void anim_once_select_script(unsigned script) { Script_Select((u8)script); }
void anim_once_set_mode(unsigned mode) { SELF(Actor)->header.mode = (u8)mode; }
unsigned anim_once_step_once(void) { return (u8)Script_AnimStepOnce(); }
unsigned anim_once_timer(void) { return SELF(Actor)->timer; }
void anim_once_set_timer(unsigned timer) { SELF(Actor)->timer = (u8)timer; }

struct AnimOncePlayStatus anim_once_status(void) {
    struct AnimOncePlayStatus status;
    Actor* work;

    work = SELF(Actor);
    status.option_flags = work->option_flags;
    status.script_pc_low = LOBU(work->script_pc);
    return status;
}

void anim_once_add_grid_actor(void) { Area_AddGridActor(); }

MATCH void Actor_TossStart(void) { session_actor_toss_start(); }
MATCH void Actor_TossLaunch(void) { session_actor_toss_launch(); }
MATCH void Actor_TossFall(void) { session_actor_toss_fall(); }
MATCH void Actor_AnimOnceStart(void) { session_actor_anim_once_start(); }
MATCH void Actor_AnimOncePlay(void) { session_actor_anim_once_play(); }

MATCH void Actor_TossRun(void) {
    switch (session_actor_toss_stage((unsigned)SELF(Actor)->header.mode)) {
    case SESSION_TOSS_START: Actor_TossStart(); return;
    case SESSION_TOSS_LAUNCH: Actor_TossLaunch(); return;
    case SESSION_TOSS_FALL: Actor_TossFall(); return;
    case SESSION_TOSS_CLEAR_SELF: Actor_ClearSelf(); return;
    default: return;
    }
}

MATCH void Actor_ClearSelf(void) { Actor_Clear(); }

MATCH void Actor_AnimOnceUpdate(void) {
    switch (session_actor_anim_once_stage((unsigned)SELF(Actor)->header.mode)) {
    case SESSION_ANIM_ONCE_START: Actor_AnimOnceStart(); return;
    case SESSION_ANIM_ONCE_PLAY: Actor_AnimOncePlay(); return;
    case SESSION_ANIM_ONCE_CLEAR_SELF: Actor_ClearSelf(); return;
    default: return;
    }
}

MATCH void Actor_ApplyLinkedOffset(void) {
    Actor* work;
    struct LinkedOffset offset = {0};
    struct LinkedOffsetResult result;

    work = SELF(Actor);
    offset.index = (unsigned)work->param.value;
    offset.slot_count = ACTOR_COUNT + PARTY_ACTOR_COUNT;
    offset.hidden = (work->header.flags & ACTOR_FLAG_HIDDEN) != 0;
    offset.screen_x = work->screen_x;
    offset.screen_y = work->screen_y;
    offset.draw_layer = work->draw_layer;
    if (offset.index < offset.slot_count) {
        offset.target_screen_x = g_Actors[offset.index].screen_x;
        offset.target_screen_y = g_Actors[offset.index].screen_y;
        offset.target_draw_layer = g_Actors[offset.index].draw_layer;
        offset.target_flags = g_Actors[offset.index].header.flags;
    }
    result = session_actor_apply_linked_offset(offset);
    if (result.write && offset.index < offset.slot_count) {
        g_Actors[offset.index].screen_x = (u16)result.screen_x;
        g_Actors[offset.index].screen_y = (s16)result.screen_y;
        g_Actors[offset.index].draw_layer = (u8)result.draw_layer;
    }
    if (result.clear_self) Actor_Clear();
}
