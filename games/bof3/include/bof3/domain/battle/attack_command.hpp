#pragma once

#include <bof3/domain/battle/examine_command.hpp>

namespace bof3::domain::battle::attack_command {

inline constexpr u16 kPadUp = 0x1000u;
inline constexpr u16 kPadDown = 0x4000u;
inline constexpr u8 kCommandAttack = 1u;

struct Host : examine_command::Host {
    u8 (*ui_mode)(void* user){};
    void (*set_ui_mode)(void* user, u8 mode){};
    u8 (*party_count)(void* user){};
};

inline void show_name(Host& h) noexcept {
    h.set_action_name(h.user, 0, 0);
    h.set_ui_step(h.user, static_cast<u8>(h.ui_step(h.user) + 1u));
}

inline void start_target(Host& h) noexcept {
    h.set_target(h.user, h.target_next(h.user, 3u));
    const u8 mode = h.ui_mode(h.user);
    h.set_selection_latch(h.user, 1u);
    h.reset_repeat(h.user);
    h.set_ui_mode(h.user, static_cast<u8>(mode + 1u));
}

inline void select_enemy_target(Host& h) noexcept {
    const u16 held = h.pressed_buttons(h.user);
    if ((held & h.cancel_mask(h.user)) != 0u) {
        h.set_ui_mode(h.user, 4u);
        return;
    }
    if ((held & h.confirm_mask(h.user)) != 0u) {
        h.set_ui_mode(h.user, 3u);
        return;
    }
    const u16 trigger = h.repeated_buttons(h.user, static_cast<u16>(held & examine_command::kPadDirectional));
    if ((trigger & (kPadUp | kPadDown)) != 0u) {
        h.set_target(h.user, h.target_next(h.user, 0u));
        h.set_ui_mode(h.user, static_cast<u8>(h.ui_mode(h.user) + 1u));
        h.play_se(h.user, examine_command::kSoundCursorMove);
        return;
    }
    examine_command::step_enemy_target(h, trigger);
}

inline void select_party_target(Host& h) noexcept {
    const u16 held = h.pressed_buttons(h.user);
    if ((held & h.cancel_mask(h.user)) != 0u) {
        h.set_ui_mode(h.user, 4u);
        return;
    }
    if ((held & h.confirm_mask(h.user)) != 0u) {
        h.set_ui_mode(h.user, 3u);
        return;
    }
    const u16 trigger = h.repeated_buttons(h.user, static_cast<u16>(held & examine_command::kPadDirectional));
    if ((trigger & (kPadUp | kPadDown)) != 0u) {
        h.set_target(h.user, h.target_next(h.user, 3u));
        h.set_ui_mode(h.user, static_cast<u8>(h.ui_mode(h.user) - 1u));
        h.play_se(h.user, examine_command::kSoundCursorMove);
        return;
    }
    const i32 upper = static_cast<i32>(h.party_count(h.user)) - 1;
    if ((trigger & examine_command::kPadRight) != 0u) {
        const i32 next = static_cast<i32>(static_cast<i8>(h.current_target(h.user))) + 1;
        h.set_target(h.user, h.target_next(h.user, h.wrap_target(h.user, upper, 0, next)));
        h.play_se(h.user, examine_command::kSoundCursorMove);
    }
    if ((trigger & examine_command::kPadLeft) != 0u) {
        const i32 prev = static_cast<i32>(static_cast<i8>(h.current_target(h.user))) - 1;
        h.set_target(h.user, h.target_prev(h.user, h.wrap_target(h.user, upper, 0, prev)));
        h.play_se(h.user, examine_command::kSoundCursorMove);
    }
}

inline void confirm(Host& h) noexcept {
    h.play_se(h.user, examine_command::kSoundConfirm);
    h.set_selection_latch(h.user, 0u);
    h.set_command_type(h.user, kCommandAttack);
    h.set_message_mode(h.user, 2u);
    h.set_phase(h.user, 1u, 0u);
    h.set_ui_step(h.user, 0u);
    h.set_ui_mode(h.user, 0u);
    h.increment_command_count(h.user);
}

inline void cancel(Host& h) noexcept {
    examine_command::cancel(h);
    h.set_ui_mode(h.user, 0u);
}

} // namespace bof3::domain::battle::attack_command
