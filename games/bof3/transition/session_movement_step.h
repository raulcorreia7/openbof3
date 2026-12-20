#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum SessionMovementRefresh {
    SESSION_MOVEMENT_REFRESH_NONE = 0,
    SESSION_MOVEMENT_REFRESH_RESTART = 1,
    SESSION_MOVEMENT_REFRESH_FINISH = 2
};

struct MovementInitSetup {
    int active;
    unsigned char timer, span, param, counter;
    int vel_z;
};

struct MovementVelocity {
    int x, y;
};

struct MovementCamera {
    int speed, height_delta;
    int scroll_x, scroll_y;
};

struct MovementStepInput {
    int pos_x, pos_y, pos_z;
    int vel_x, vel_y, vel_z;
    unsigned char counter;
    int vz_delta;
};

struct MovementAdvance {
    int pos_x, pos_y, pos_z;
    unsigned char counter;
    int vel_z;
};

struct MovementSurfaceInput {
    int vel_z, height, pos_z;
    int start_vel_z;
    unsigned char landing_script, flags, mode;
};

struct MovementSurface {
    int pos_z;
    int clamped, stop, landing, set_mirror;
    unsigned char mirror;
};

struct MovementRestart {
    unsigned char counter, param;
};

int session_movement_init_is_camera(unsigned owner);
struct MovementInitSetup session_movement_init_setup(unsigned size, int dir_x, int dir_y, int vz_start);
struct MovementVelocity session_movement_init_velocity(int dir_x, int dir_y, unsigned counter, unsigned span);
struct MovementCamera session_movement_init_camera(unsigned size, int dir_x, int dir_y, int party_x, int party_y);
struct MovementAdvance session_movement_advance(struct MovementStepInput input);
struct MovementSurface session_movement_surface(struct MovementSurfaceInput input);
unsigned session_movement_refresh(unsigned counter, unsigned param);
struct MovementRestart session_movement_restart(unsigned param, unsigned scale);

#ifdef __cplusplus
}
#endif
