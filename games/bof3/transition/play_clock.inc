#include "session_play_clock.h"

static struct SessionPlayClockTime session_play_clock_read(const GameClock* clock) {
    struct SessionPlayClockTime time;
    time.hours = clock->hours;
    time.minutes = clock->minutes;
    time.seconds = clock->seconds;
    time.thirtieths = clock->thirtieths;
    return time;
}

static void session_play_clock_write(GameClock* clock, const struct SessionPlayClockTime* time) {
    clock->hours = (u8)time->hours;
    clock->minutes = (u8)time->minutes;
    clock->seconds = (u8)time->seconds;
    clock->thirtieths = (u8)time->thirtieths;
}

MATCH void Game_UpdateClock(void) {
    struct SessionPlayClockState state;

    state.play_clock = session_play_clock_read(&g_SaveData.play_clock);
    state.celerity_timer = session_play_clock_read(&g_SaveData.celerity_timer);
    state.bonebreak_timer = session_play_clock_read(&g_SaveData.bonebreak_timer);
    state = session_play_clock_update(state, g_GameRequest == GAME_REQUEST_SCENE_CAMERA, GAME_CLOCK_MAX_HOURS);
    session_play_clock_write(&g_SaveData.play_clock, &state.play_clock);
    session_play_clock_write(&g_SaveData.celerity_timer, &state.celerity_timer);
    session_play_clock_write(&g_SaveData.bonebreak_timer, &state.bonebreak_timer);
}
