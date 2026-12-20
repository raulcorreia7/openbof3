#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct TossPosition {
    int x, y, z;
};

struct TossLaunchState {
    int x, y, z;
    int vx, vy, vz;
    int gravity;
    int floor;
    unsigned mode, step;
    int offscreen;
};

struct TossFallState {
    int counter, floor;
    unsigned mode;
    int offscreen;
};

struct TossMotion {
    int z, vz, gravity;
};

struct AnimOncePlayStatus {
    unsigned option_flags, script_pc_low;
};

struct LinkedOffset {
    unsigned index;
    unsigned slot_count;
    int hidden;
    unsigned screen_x;
    int screen_y;
    unsigned draw_layer;
    unsigned target_screen_x;
    int target_screen_y;
    unsigned target_draw_layer;
    unsigned target_flags;
};

struct LinkedOffsetResult {
    int write;
    unsigned screen_x;
    int screen_y;
    unsigned draw_layer;
    int clear_self;
};

enum SessionTossStage {
    SESSION_TOSS_NONE = 0,
    SESSION_TOSS_START,
    SESSION_TOSS_LAUNCH,
    SESSION_TOSS_FALL,
    SESSION_TOSS_CLEAR_SELF
};

enum SessionAnimOnceStage {
    SESSION_ANIM_ONCE_NONE = 0,
    SESSION_ANIM_ONCE_START,
    SESSION_ANIM_ONCE_PLAY,
    SESSION_ANIM_ONCE_CLEAR_SELF
};

void session_actor_toss_start(void);
void session_actor_toss_launch(void);
void session_actor_toss_fall(void);
void session_actor_anim_once_start(void);
void session_actor_anim_once_play(void);
enum SessionTossStage session_actor_toss_stage(unsigned mode);
enum SessionAnimOnceStage session_actor_anim_once_stage(unsigned mode);
struct LinkedOffsetResult session_actor_apply_linked_offset(struct LinkedOffset state);

unsigned toss_leader_facing(void);
void toss_set_direction(unsigned direction);
void toss_select_scene(unsigned record);
void toss_set_scale_flag(unsigned flag);
void toss_set_active_flags(unsigned flags);
void toss_set_mirror(unsigned mirror);
void toss_select_script(unsigned script);
struct TossPosition toss_source_position(void);
void toss_set_position_x(int value);
void toss_set_position_y(int value);
void toss_set_tint_flags(unsigned flags);
void toss_set_position_z(int value);
void toss_set_tint_rgb(unsigned r, unsigned g, unsigned b);
void toss_move_route(unsigned move_mode, unsigned flags, unsigned direction);
void toss_launch(void);

struct TossLaunchState toss_launch_state(void);
void toss_load_arc(int vz, int gravity, unsigned mode);
void toss_set_position(int x, int y, int z);
void toss_set_vertical_speed(int vz);
void toss_anim_loop(void);
void toss_set_draw_mode(void);

struct TossFallState toss_fall_state(void);
void toss_set_mode(unsigned mode);
void toss_play_fall_sound(void);
struct TossMotion toss_motion(void);

unsigned anim_once_script_section(void);
void anim_once_select_scene(unsigned record);
void anim_once_set_scale_flag(unsigned flag);
void anim_once_set_active_flags(unsigned flags);
unsigned anim_once_action_byte(void);
void anim_once_set_mirror(unsigned mirror);
void anim_once_select_script(unsigned script);
void anim_once_set_mode(unsigned mode);
unsigned anim_once_step_once(void);
unsigned anim_once_timer(void);
void anim_once_set_timer(unsigned timer);
struct AnimOncePlayStatus anim_once_status(void);
void anim_once_add_grid_actor(void);

#ifdef __cplusplus
}
#endif
