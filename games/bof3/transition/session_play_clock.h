#pragma once

#ifdef __cplusplus
  #include <bof3/play_clock.hpp>
const bof3::PlayClock& session_play_clock();

extern "C" {
#endif

struct SessionPlayClockTime {
    unsigned char hours;
    unsigned char minutes;
    unsigned char seconds;
    unsigned char thirtieths;
};

struct SessionPlayClockState {
    struct SessionPlayClockTime play_clock;
    struct SessionPlayClockTime celerity_timer;
    struct SessionPlayClockTime bonebreak_timer;
};

struct SessionPlayClockState session_play_clock_update(struct SessionPlayClockState state, int camera,
                                                       unsigned hour_limit);

#ifdef __cplusplus
}
#endif
