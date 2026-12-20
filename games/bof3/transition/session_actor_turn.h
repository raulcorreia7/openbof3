#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct SessionTurnDelta {
    int x, y, z;
};

struct SessionActorTurnRandom {
    unsigned direction;
    int changed;
};

unsigned session_actor_turn_slots(void);
int session_actor_turn_ramp_active(unsigned mode);
void session_actor_turn_clear(unsigned slot);
struct SessionTurnDelta session_actor_turn_step(unsigned slot);
struct SessionActorTurnRandom session_actor_turn_random(unsigned direction, unsigned roll);
void session_actor_turn_start(unsigned slot, int frames_xy, int frames_z, int x, int y, int z);
int session_actor_turn_moving(unsigned slot);
int session_actor_turn_locked(unsigned slot);
void session_actor_turn_toggle(unsigned slot);
void session_actor_turn_lock(unsigned slot);
void session_actor_turn_stop(unsigned slot);
void session_actor_turn_pitch(unsigned slot, int frames, int delta);
void session_actor_turn_mirror(unsigned slot, int frames, int angle);

#ifdef __cplusplus
}
#endif
