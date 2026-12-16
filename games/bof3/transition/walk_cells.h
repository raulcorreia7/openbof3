#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum { WALK_KEEP, WALK_STOP, WALK_HORIZONTAL, WALK_VERTICAL, WALK_CLOCKWISE };

unsigned walk_cells(const unsigned char* scratch, unsigned size, const unsigned char* slots, unsigned count, int wide,
                    int straight);
unsigned walk_cell_action(unsigned cell);

struct WalkSample {
    unsigned code;
    int step, drop;
};
struct WalkSample walk_sample(unsigned cell, unsigned approach, unsigned facing, int follower, int world_map,
                              int gate_open);
int walk_step_high(int step, int height);
unsigned walk_blocked_facing(unsigned center, unsigned horizontal, unsigned vertical);

#ifdef __cplusplus
}
#endif
