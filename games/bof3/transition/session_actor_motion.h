#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct ActorMotionPoint {
    int x, y;
};

struct ActorMotionSelf {
    int var0, var1;
    unsigned char active_flags, counter, timer;
    int scale_x, scale_y, angle_x, angle_y, angle_z;
};

struct ActorMotionCurrent {
    unsigned char interaction_flags, timer_75, script_count, target_direction, callback_index, move_timer;
    unsigned short script_cursor, roll_90;
};

struct ActorMotionReset {
    struct ActorMotionSelf self;
    struct ActorMotionCurrent current;
};

struct ActorMotionPoint session_actor_motion_apply(struct ActorMotionPoint position, int velocity_x, int velocity_y);
struct ActorMotionReset session_actor_motion_reset(struct ActorMotionReset state);

#ifdef __cplusplus
}
#endif
