#pragma once

#ifdef __cplusplus
extern "C" {
#else
typedef struct CageState CageState;
typedef struct CageInput CageInput;
typedef struct CageUpdate CageUpdate;
#endif

struct CageState {
    unsigned phase, timer, taps, idle, signal;
};

struct CageInput {
    CageState state;
    unsigned frame, facing;
    int window_idle, up, right, down, left, direction;
};

struct CageUpdate {
    CageState after, during;
    int x, y, direction, clear_before, clear_after;
    int start, tilt, rattle, fade_out, woods;
};

CageUpdate session_cage(CageInput input);
#ifdef __cplusplus
}
#endif
