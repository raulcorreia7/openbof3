#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct CollisionActor {
    int x, y, height, dx, dy;
    unsigned reach, ticks;
    int active, self, hidden;
};

enum CollisionSearch { COLLISION_ACTOR, COLLISION_PARTY, COLLISION_FACING };
int session_actor_overlap(int x, int y, int height, unsigned reach, struct CollisionActor target);
int session_actor_floor(int height, int floor);
int session_actor_search(int x, int y, int height, unsigned reach, enum CollisionSearch kind, unsigned count);
struct CollisionActor collision_actor_at(unsigned slot, int party);
void collision_signal(unsigned slot);

struct ClimbFollowerState {
    int target_climbing;
    int target_height;
    int self_height;
};

int session_reach_separated(int from_x, int from_y, int to_x, int to_y, unsigned reach, unsigned other_reach);
int session_reach_footprint(int pos_x, int pos_y, unsigned reach, unsigned (*clearance)(int, int));
short session_terrain_height(int x, int y, unsigned width, unsigned height, const signed char* corners,
                             const signed char* lifts, int offset, unsigned facing, unsigned char* step);
int session_cell_blocked(unsigned cell_code);
int session_step_too_high(int step_flag, int height);

void session_climb_dispatch(int follower, unsigned step, unsigned phase);
void session_climb_start_grab(void);
void session_climb_mount_approach_begin(void);
int session_climb_mount_approach(void);
int session_climb_mount_turn(void);
int session_climb_mount_turn_wait(void);
int session_climb_mount_lower(void);
void session_climb_dismount_begin(void);
int session_climb_dismount_rise(void);
int session_climb_dismount_exit_begin(void);
int session_climb_dismount_exit(void);

// Guest-side callbacks supplied by area_collision.inc.
unsigned climb_facing(void);
void climb_flip_facing(void);
unsigned climb_span(void);
int climb_is_leader(void);
int climb_can_scroll(void);
int climb_anim_frame_due(void);
unsigned climb_timer(void);
unsigned climb_set_timer(unsigned ticks);
unsigned climb_counter(void);
unsigned climb_set_counter(unsigned value);
int climb_height(void);
int climb_set_height(int z);
int climb_shift_height(int delta);
int climb_floor_height(void);
int climb_ahead_height(void);
int climb_grip(void);
int climb_rise_step(void);
void climb_set_step(unsigned step);
void climb_set_phase(unsigned phase);
unsigned climb_prepare_walk(unsigned rate);
void climb_move(void);
void climb_request_anim(unsigned script);
void climb_select_anim(unsigned script);
void climb_anim_loop(void);
int climb_anim_step_once(void);
void climb_clear_palette(void);
void climb_restore_palette(void);
void climb_scroll_advance(int z);
void climb_scroll_walk(void);
void climb_finish_exit(void);
void climb_leave_bottom(void);
void climb_begin_jump_fall(int gravity);
unsigned climb_leader_input(void);
struct ClimbFollowerState climb_follower_guide(void);

#ifdef __cplusplus
}
#endif
