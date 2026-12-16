#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum
#ifdef __cplusplus
    : unsigned char
#endif
{
    WALK_WAIT,
    WALK_TRY_STEP,
    WALK_TURN,
    WALK_RELEASE,
    WALK_CAMERA,
    WALK_GATHER,
    WALK_OBSERVE
};
enum
#ifdef __cplusplus
    : unsigned char
#endif
{
    WALK_ADVANCE,
    WALK_BLOCKED,
    WALK_LADDER,
    WALK_PASSAGE,
    WALK_EXIT,
    WALK_JUMP,
    WALK_CLIMB,
    WALK_INTERRUPTED
};

unsigned party_walk_leader(int locked, int (*request)(unsigned), int (*turning)(void), int (*input)(void));
unsigned party_walk_follower(int camera, int gathering, int busy, int (*request)(unsigned), int (*personal)(void),
                             int (*idle)(void));
unsigned party_walk_move(int follower, unsigned action);
int party_walk_ascending(unsigned facing);
int party_walk_clear_marker(int remaining, int (*occupied)(void));
int party_walk_marker_steps(void);

#ifdef __cplusplus
}
#endif
