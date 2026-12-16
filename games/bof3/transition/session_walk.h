#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __cplusplus
using WalkHook = signed char (*)(int, int);
#else
typedef signed char (*WalkHook)(int, int);
#endif

struct WalkHeight {
    int floor, actor, step;
};
struct WalkLink {
    int found, leader;
};
struct WalkDecision {
    unsigned action;
    int change_area, walking, ladder, passage;
    int stop_camera, restore_facing;
};

struct WalkSpeed {
    int dx, dy;
    unsigned ticks;
};

struct WalkSpeed session_walk_velocity(unsigned facing, unsigned rate, int wide, int dx, int dy);
int session_walk_scroll(int leader, int locked);
int session_walk_rise(int delta, unsigned ticks);
int session_walk_retry(int delta);
int session_walk_hook(int x, int y, WalkHook scenario, WalkHook fallback);
struct WalkDecision session_walk(unsigned terrain, unsigned facing, unsigned rate, int wide, int camera);

int walk_project(unsigned ticks, unsigned distance, int camera);
struct WalkHeight walk_height(int stage);
struct WalkLink walk_link(int stage);
void walk_read_floor(void);
int walk_set_palette(void);
void walk_play_exit(int sound);

#ifdef __cplusplus
}
#endif
