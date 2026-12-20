#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct StatusFadePalette {
    int red, green, blue, flags;
} StatusFadePalette;

typedef struct StatusFadeFlashStart {
    unsigned count;
    int offset, shade;
} StatusFadeFlashStart;

typedef struct StatusFadeFlashRaise {
    unsigned count;
    int shade;
    int advance;
} StatusFadeFlashRaise;

typedef struct StatusFadeFlashLower {
    unsigned count;
    int shade;
    int finished;
} StatusFadeFlashLower;

typedef struct StatusFadeFadeStep {
    unsigned char count;
    int finished;
} StatusFadeFadeStep;

typedef struct StatusFadeCountdown {
    unsigned char count;
    int finished;
} StatusFadeCountdown;

int session_status_fade_start(unsigned status, StatusFadePalette* fade);
unsigned session_status_fade_spawn_type(int active);
unsigned session_status_fade_spawn_count(void);
int session_status_fade_recovery_chance(unsigned counter, int percent_roll);
int session_status_fade_recovery_success(unsigned resistance, int roll);
StatusFadeFlashStart session_status_fade_flash_start(void);
StatusFadeFlashRaise session_status_fade_flash_raise(unsigned count, int shade);
StatusFadeFlashLower session_status_fade_flash_lower(unsigned count, int shade);
unsigned char session_status_fade_fade_start(void);
StatusFadeFadeStep session_status_fade_fade_raise(unsigned char count);
unsigned session_status_fade_effect_script(unsigned trait_mask);
unsigned char session_status_fade_effect_wait(void);
StatusFadeCountdown session_status_fade_effect_countdown(unsigned char count);

#ifdef __cplusplus
}
#endif
