#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct JumpApproach {
    int x, y;
    unsigned rate, size;
};

struct JumpHeight {
    int position, floor, speed;
};

void session_jump(unsigned phase, unsigned remaining);
void jump_begin(unsigned grade);
int jump_animation(void);
struct JumpApproach jump_approach(void);
void jump_launch(int dx, int dy, int rise, int gravity, unsigned ticks, unsigned speed);
void jump_travel(int drop, unsigned ticks);
void jump_advance(void);
struct JumpHeight jump_height(void);
void jump_land(int floor, int hard);
void jump_animate(int respect_lock);
int jump_walk(void);
void jump_release(void);

#ifdef __cplusplus
}
#endif
