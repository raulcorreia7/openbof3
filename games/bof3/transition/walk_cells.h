#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum { WALK_KEEP, WALK_STOP, WALK_HORIZONTAL, WALK_VERTICAL, WALK_CLOCKWISE };

unsigned walk_cells(const unsigned char* scratch, unsigned size, const unsigned char* slots, unsigned count, int wide,
                    int straight);
unsigned walk_cell_action(unsigned cell);
unsigned walk_blocked_facing(unsigned center, unsigned horizontal, unsigned vertical);

#ifdef __cplusplus
}
#endif
