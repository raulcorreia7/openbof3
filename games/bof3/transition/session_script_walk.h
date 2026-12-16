#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum
#ifdef __cplusplus
    : unsigned char
#endif
{
    ROUTE_FINISH,
    ROUTE_MESSAGE,
    ROUTE_FACE_MESSAGE,
    ROUTE_FADE_OUT,
    ROUTE_FADE_IN,
    ROUTE_WALK,
    ROUTE_TURN
};
enum
#ifdef __cplusplus
    : unsigned char
#endif
{
    ROUTE_READ,
    ROUTE_CONTINUE,
    ROUTE_REPEAT
};

int script_walk_align(int coordinate);
unsigned script_walk_record(unsigned flags, int blocked, int locked, int moving);
unsigned script_walk_motion(unsigned ticks, unsigned repeats);

#ifdef __cplusplus
}
#endif
