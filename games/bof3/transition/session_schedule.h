#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct ScriptState;
struct ActorRoute {
    struct ScriptState* state;
    unsigned char* stream;
    unsigned short* cursor;
    unsigned char* count;
    unsigned char opcode;
};

unsigned actor_schedule_run(struct ActorRoute* route, unsigned facing);
int route_variable(struct ActorRoute* route);
int route_value(unsigned key);
void route_resolve(struct ActorRoute* route);
int route_hook(struct ActorRoute* route);
int route_busy(struct ActorRoute* route);
void route_walk(struct ActorRoute* route, unsigned facing, unsigned steps);
void route_wait(struct ActorRoute* route, unsigned delay);
unsigned route_effect(struct ActorRoute* route, unsigned facing);

#ifdef __cplusplus
}
#endif
