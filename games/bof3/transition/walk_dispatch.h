#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct WalkActor {
    unsigned facing;
    int wide, bypass, offset_x, offset_y, world_map;
};
struct WalkGoal {
    int x, y;
};

void session_floor_reaction(int blinking);
unsigned floor_prepare(void);
unsigned floor_probe(unsigned facing);
int floor_occupied(void);
void floor_clear(int cancel);
void floor_begin(void);
unsigned floor_debit(void);
void floor_move(void);
void floor_apply(void);
void floor_flash(unsigned facing, unsigned ticks);
unsigned floor_moving(void);
unsigned floor_remaining(void);
void floor_display(unsigned remaining, int hidden, int finished);

unsigned session_walk_terrain(void);
struct WalkActor walk_actor(void);
struct WalkGoal walk_fill(int wide);
void walk_stage(int wide, int corner, int leading, int spread, int horizontal);
unsigned walk_cell(unsigned slot);
unsigned walk_exit(unsigned slot);
void walk_face(unsigned facing);
void walk_snap(int horizontal);
int walk_resolve(int wide);
int walk_avoid(int horizontal, int wide, unsigned facing, unsigned code);
int walk_high(struct WalkGoal goal, int horizontal, int offset, int half);
void walk_redirect(struct WalkGoal goal);

#ifdef __cplusplus
}
#endif
