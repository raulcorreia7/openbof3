#pragma once

// Pass values across the overlay boundary. A request to change areas or start
// a battle can suspend the caller, so no reference to the world may escape.
typedef struct {
    unsigned phase, timer, strength, request, frame, room_step;
    int escape, blocked, idle, quake;
    unsigned (*roll)(void);
    int (*ready)(void);
} WhelpDispatch;

typedef struct {
    unsigned phase, timer, strength, signal;
    int height, focus, shake, request_delta;
    int begin, reset_camera, spawn, white_out, hide, stream, enter, music;
    unsigned party, battle;
    int resume, leave;
} WhelpUpdate;

#ifdef __cplusplus
extern "C"
#endif
    WhelpUpdate
    session_whelp(WhelpDispatch input);
