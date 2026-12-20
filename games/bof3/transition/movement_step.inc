#include "session_movement_step.h"

static s8 movement_init_impl(void* entry, s8 dir_x, s8 dir_y, s16 vz_start, s16 vz_delta, u8 landing_script,
                             u8 flags) {
    unsigned size;
    unsigned owner;
    struct MovementInitSetup setup;
    struct MovementVelocity velocity;
    struct MovementCamera camera;

    (void)vz_delta;
    (void)landing_script;
    (void)flags;

    size = (unsigned)g_RouteSpeedScale[((u8*)entry)[4]];
    setup = session_movement_init_setup(size, (int)dir_x, (int)dir_y, (int)vz_start);
    if (setup.active == 0) {
        return 0;
    }
    SELF(Actor)->timer = (u8)setup.timer;
    SELF(Actor)->param.value = (u8)setup.param;
    SELF(Actor)->counter = (u8)setup.counter;
    SELF(Actor)->vel.z = (s32)setup.vel_z;

    owner = (unsigned)(u8)Actor_GetOwner();
    if (session_movement_init_is_camera(owner) == 0) {
        velocity = session_movement_init_velocity((int)dir_x, (int)dir_y, (unsigned)SELF(Actor)->counter,
                                                  (unsigned)setup.span);
        if (setup.span != 0) {
            SELF(Actor)->vel.x = (s32)velocity.x;
            SELF(Actor)->vel.y = (s32)velocity.y;
        } else {
            SELF(Actor)->vel.y = (s32)velocity.y;
            SELF(Actor)->vel.x = (s32)velocity.x;
        }
        SELF(Actor)->vars[1] = 1;
    } else {
        camera = session_movement_init_camera(size, (int)dir_x, (int)dir_y, (int)g_PartyPos.x.fixed,
                                              (int)g_PartyPos.y.fixed);
        g_AreaCameraSpeed = (s16)camera.speed;
        g_AreaCameraHeightDelta = (s16)camera.height_delta;
        g_AreaCamera.scroll_x.fixed = (s32)camera.scroll_x;
        g_AreaCamera.scroll_y.fixed = (s32)camera.scroll_y;
        SELF(Actor)->vars[1] = 2;
    }
    return 1;
}

static s8 movement_step_impl(void* entry, s8 dir_x, s8 dir_y, s16 vz_start, s16 vz_delta, u8 landing_script,
                             u8 flags) {
    Actor* work;
    s32 speed;
    s16 height;
    u8 param;
    unsigned refresh;
    unsigned scale;
    struct MovementStepInput step_input;
    struct MovementAdvance advance;
    struct MovementSurfaceInput surface_input;
    struct MovementSurface surface;
    struct MovementRestart restart;

    (void)dir_x;
    (void)dir_y;
    (void)vz_start;

    work = SELF(Actor);
    speed = work->vel.z;
    step_input.pos_x = work->pos.x.fixed;
    step_input.pos_y = work->pos.y.fixed;
    step_input.pos_z = (int)COORD_INT(work->pos.z);
    step_input.vel_x = work->vel.x;
    step_input.vel_y = work->vel.y;
    step_input.vel_z = work->vel.z;
    step_input.counter = (unsigned char)work->counter;
    step_input.vz_delta = (int)vz_delta;
    advance = session_movement_advance(step_input);
    work->pos.x.fixed = (s32)advance.pos_x;
    work->pos.y.fixed = (s32)advance.pos_y;
    COORD_INT(work->pos.z) = (s16)advance.pos_z;
    work->counter = (u8)advance.counter;
    work->vel.z = (s32)advance.vel_z;

    height = Area_HeightSample(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed);
    surface_input.vel_z = SELF(Actor)->vel.z;
    surface_input.height = (int)height;
    surface_input.pos_z = (int)COORD_INT(SELF(Actor)->pos.z);
    surface_input.start_vel_z = speed;
    surface_input.landing_script = landing_script;
    surface_input.flags = flags;
    surface_input.mode = SELF(Actor)->vars[3];
    surface = session_movement_surface(surface_input);
    if (surface.clamped) {
        COORD_INT(SELF(Actor)->pos.z) = (s16)surface.pos_z;
    }
    if (surface.stop) {
        SELF(Actor)->vars[1] = 0;
        return 0;
    }
    if (surface.landing) {
        if (surface.set_mirror) {
            SELF(Actor)->mirror = (u8)surface.mirror;
        }
        Script_Request(landing_script);
    }

    param = SELF(Actor)->param.value;
    refresh = session_movement_refresh((unsigned)SELF(Actor)->counter, (unsigned)param);
    if (refresh == SESSION_MOVEMENT_REFRESH_RESTART) {
        scale = (unsigned)g_RouteSpeedScale[((ScriptState*)entry)->move_mode];
        restart = session_movement_restart((unsigned)param, scale);
        SELF(Actor)->counter = (u8)restart.counter;
        SELF(Actor)->param.value = (u8)restart.param;
    } else if (refresh == SESSION_MOVEMENT_REFRESH_FINISH) {
        Actor_ApplyVelocity();
        SELF(Actor)->vars[1] = 3;
    }
    Actor_TurnRampStep((void*)entry);
    return 1;
}
