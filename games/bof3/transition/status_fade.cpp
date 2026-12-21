#include <bof3/combat_formulas.hpp>
#include <bof3/status_fade.hpp>
#include <bof3/types.hpp>

#include "session_combat.h"
#include "session_status_fade.h"

using bof3::u32;

bof3::i32 session_status_fade_start(bof3::u32 status, StatusFadePalette* fade) {
    const auto result = session_combat().fade.start_status(static_cast<u32>(status));
    if (!result.active || !fade) return 0;
    fade->red = result.palette.red;
    fade->green = result.palette.green;
    fade->blue = result.palette.blue;
    fade->flags = result.palette.flags;
    return 1;
}

bof3::u32 session_status_fade_spawn_type(bof3::i32 active) {
    return session_combat().fade.spawn_effect_type(active != 0);
}

bof3::u32 session_status_fade_spawn_count(void) {
    return session_combat().fade.spawn_initial_count;
}

bof3::i32 session_status_fade_recovery_chance(bof3::u32 counter, bof3::i32 percent_roll) {
    return session_combat().fade.chance_passes(counter, percent_roll) ? 1 : 0;
}

bof3::i32 session_status_fade_recovery_success(bof3::u32 resistance, bof3::i32 roll) {
    return session_combat().fade.recovery_passes(resistance, roll) ? 1 : 0;
}

StatusFadeFlashStart session_status_fade_flash_start(void) {
    const auto start = session_combat().fade.start_flash();
    return {start.count, start.offset, start.shade};
}

StatusFadeFlashRaise session_status_fade_flash_raise(bof3::u32 count, bof3::i32 shade) {
    const auto step = session_combat().fade.raise_flash(count, shade);
    return {step.count, step.shade, step.advance ? 1 : 0};
}

StatusFadeFlashLower session_status_fade_flash_lower(bof3::u32 count, bof3::i32 shade) {
    const auto step = session_combat().fade.lower_flash(count, shade);
    return {step.count, step.shade, step.finished ? 1 : 0};
}

bof3::u8 session_status_fade_fade_start(void) {
    return static_cast<bof3::u8>(session_combat().fade.start_fade());
}

StatusFadeFadeStep session_status_fade_fade_raise(bof3::u8 count) {
    const auto step = session_combat().fade.raise_fade(count);
    return {static_cast<bof3::u8>(step.count), step.finished ? 1 : 0};
}

bof3::u32 session_status_fade_effect_script(bof3::u32 trait_mask) {
    return session_combat().fade.script_for_effect(trait_mask);
}

bof3::u8 session_status_fade_effect_wait(void) {
    return static_cast<bof3::u8>(session_combat().fade.effect_wait_count());
}

StatusFadeCountdown session_status_fade_effect_countdown(bof3::u8 count) {
    const auto step = session_combat().fade.step_effect_countdown(count);
    return {static_cast<bof3::u8>(step.count), step.finished ? 1 : 0};
}
