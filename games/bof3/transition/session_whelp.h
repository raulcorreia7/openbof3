#pragma once

// Pass values across the overlay boundary. A request to change areas or start
// a battle can suspend the caller, so no reference to the world may escape.
enum WhelpSequence { WHELP_AWAKENING, WHELP_ESCAPE, WHELP_CAPTURE, WHELP_BREAKOUT, WHELP_DOCK, WHELP_RAILCAR };
enum TrainCue {
    TRAIN_WAIT,
    TRAIN_ROUTE,
    TRAIN_BATTLE,
    TRAIN_MESSAGE,
    TRAIN_FOCUS,
    TRAIN_HOIST,
    TRAIN_PAN,
    TRAIN_MUSIC,
    TRAIN_DOCK,
    TRAIN_BREAKOUT,
    TRAIN_LEAVE_DOCK,
    TRAIN_APPROACH,
    TRAIN_BOARD
};

typedef struct {
    unsigned phase, timer, strength, request, frame, room_step;
    enum WhelpSequence sequence;
    int blocked, idle, quake;
    unsigned (*roll)(void);
    int (*ready)(void);
} WhelpDispatch;

typedef struct {
    unsigned phase, timer, strength, signal;
    int height, focus, shake, request_delta;
    int begin, reset_camera, spawn, white_out, hide, stream, enter, music;
    unsigned party, battle;
    int resume, leave, rattle;
    enum TrainCue train;
} WhelpUpdate;

typedef struct {
    unsigned scene;
    int blocks_step, script_active;
} MineHit;

#ifdef __cplusplus
extern "C" {
#endif
void session_whelp_reset(void);
void session_whelp_prepare(WhelpDispatch* frame);
WhelpUpdate session_whelp(WhelpDispatch input);
int session_whelp_commit(enum WhelpSequence sequence, const WhelpUpdate* update);
MineHit session_mine_step(unsigned area, unsigned room, int column, const unsigned char* flags, unsigned size);
#ifdef __cplusplus
}
#endif
