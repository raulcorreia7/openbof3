#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct SessionActorTurnRamp {
    unsigned char flags;
    signed char frames_xy;
    signed char frames_z;
    unsigned char unk_03;
    int dx, dy, dz;
};

struct SessionActorTurnStep {
    struct SessionActorTurnRamp ramp;
    int step_xy, step_z;
};

struct SessionActorTurnRandom {
    unsigned direction;
    int changed;
};

int session_actor_turn_ramp_active(unsigned mode);
struct SessionActorTurnRamp session_actor_turn_clear(struct SessionActorTurnRamp ramp);
struct SessionActorTurnStep session_actor_turn_step(struct SessionActorTurnRamp ramp);
struct SessionActorTurnRandom session_actor_turn_random(unsigned direction, unsigned roll);

#ifdef __cplusplus
}
#endif
