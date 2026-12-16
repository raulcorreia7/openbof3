#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void session_ladder(int down, unsigned phase);
void ladder_advance(void);
void ladder_select(unsigned step);
void ladder_animate(void);
void ladder_change_area(void);
int ladder_shift(int delta);
int ladder_floor(void);
int ladder_target(void);
int ladder_grip(void);
int ladder_fade(int delta);
void ladder_place(int down, int height, unsigned reach);
void ladder_grab(void);
void ladder_rise_begin(void);
void ladder_clear_entry(void);
int ladder_rise(void);
int ladder_exit_begin(void);
int ladder_exit(void);
void ladder_begin(void);
int ladder_approach(void);
int ladder_turn(void);
int ladder_wait(void);
int ladder_lower(void);
void ladder_touch(int floor, unsigned ticks);
int ladder_frame_due(void);
unsigned ladder_pose(void);
void ladder_delay(unsigned ticks);
void ladder_release(void);

#ifdef __cplusplus
}
#endif
