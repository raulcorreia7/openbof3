#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct Actor;
struct ScriptState;
struct ActorRoute {
    struct ScriptState* state;
    unsigned char* stream;
    unsigned short* cursor;
    unsigned char* count;
    unsigned char opcode;
    const unsigned char* lengths;
    unsigned char attach_mode;
    struct Actor* actor;
};

unsigned actor_schedule_run(struct ActorRoute* route, unsigned facing);
int route_variable(struct ActorRoute* route);
int route_value(unsigned key);
void route_turn(struct ActorRoute* route, int x, int y, int z, int frames);
int route_cue_frame(struct ActorRoute* route, unsigned* current, unsigned* previous);
void route_play(unsigned cue, unsigned range);
unsigned route_direction(struct ActorRoute* route);
void route_orient(struct ActorRoute* route, unsigned direction);
unsigned route_select(struct ActorRoute* route, unsigned script);
void route_claim(struct ActorRoute* route, unsigned kind, int velocity, int selection);
void route_spawn(struct ActorRoute* route, unsigned kind, int velocity, int selection);
int route_helper_active(struct ActorRoute* route);
int route_hook(struct ActorRoute* route);
int route_busy(struct ActorRoute* route);
void route_walk(struct ActorRoute* route, unsigned facing, unsigned steps);
void route_wait(struct ActorRoute* route, unsigned delay);
unsigned route_effect(struct ActorRoute* route, unsigned facing);

#ifdef __cplusplus
}
#endif
