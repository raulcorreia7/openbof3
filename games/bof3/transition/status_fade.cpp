#include <bof3/combat_formulas.hpp>
#include <bof3/status_fade.hpp>

#include "session_combat.h"
#include "session_status_fade.h"

#include <cstdint>

int session_status_fade_start(unsigned status, StatusFadePalette* fade) {
    const auto result = session_combat().fade.start_status(static_cast<std::uint32_t>(status));
    if (!result.active || !fade) return 0;
    fade->red = result.palette.red;
    fade->green = result.palette.green;
    fade->blue = result.palette.blue;
    fade->flags = result.palette.flags;
    return 1;
}

unsigned session_status_fade_spawn_type(int active) {
    return session_combat().fade.spawn_effect_type(active != 0);
}

unsigned session_status_fade_spawn_count(void) {
    return session_combat().fade.spawn_initial_count;
}

int session_status_fade_recovery_chance(unsigned counter, int percent_roll) {
    return session_combat().fade.chance_passes(counter, percent_roll) ? 1 : 0;
}

int session_status_fade_recovery_success(unsigned resistance, int roll) {
    return session_combat().fade.recovery_passes(resistance, roll) ? 1 : 0;
}

StatusFadeFlashStart session_status_fade_flash_start(void) {
    const auto start = session_combat().fade.start_flash();
    return {start.count, start.offset, start.shade};
}

StatusFadeFlashRaise session_status_fade_flash_raise(unsigned count, int shade) {
    const auto step = session_combat().fade.raise_flash(count, shade);
    return {step.count, step.shade, step.advance ? 1 : 0};
}

StatusFadeFlashLower session_status_fade_flash_lower(unsigned count, int shade) {
    const auto step = session_combat().fade.lower_flash(count, shade);
    return {step.count, step.shade, step.finished ? 1 : 0};
}

unsigned char session_status_fade_fade_start(void) {
    return static_cast<unsigned char>(session_combat().fade.start_fade());
}

StatusFadeFadeStep session_status_fade_fade_raise(unsigned char count) {
    const auto step = session_combat().fade.raise_fade(count);
    return {static_cast<unsigned char>(step.count), step.finished ? 1 : 0};
}

unsigned session_status_fade_effect_script(unsigned trait_mask) {
    return session_combat().fade.script_for_effect(trait_mask);
}

unsigned char session_status_fade_effect_wait(void) {
    return static_cast<unsigned char>(session_combat().fade.effect_wait_count());
}

StatusFadeCountdown session_status_fade_effect_countdown(unsigned char count) {
    const auto step = session_combat().fade.step_effect_countdown(count);
    return {static_cast<unsigned char>(step.count), step.finished ? 1 : 0};
}
