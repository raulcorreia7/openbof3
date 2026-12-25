#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3::domain::battle::examine_command {

inline constexpr u32 kSoundCursorMove = 0x101u;
inline constexpr u32 kSoundConfirm = 0x104u;
inline constexpr u32 kSoundCancel = 0x106u;
inline constexpr u16 kPadLeft = 0x8000u;
inline constexpr u16 kPadRight = 0x2000u;
inline constexpr u16 kPadDirectional = 0xF000u;
inline constexpr u8 kCommandExamine = 0u;
inline constexpr u32 kDamageFlagExamining = 0x01u;

struct Host {
    void* user{};
    u8 (*ui_step)(void* user){};
    void (*set_ui_step)(void* user, u8 step){};
    void (*set_phase)(void* user, u8 step, u8 sub_step){};
    void (*set_selection_latch)(void* user, u8 latch){};
    void (*reset_repeat)(void* user){};
    u8 (*target_next)(void* user, u8 start){};
    u8 (*target_prev)(void* user, u8 start){};
    u8 (*wrap_target)(void* user, i32 upper, i32 lower, i32 candidate){};
    u8 (*current_target)(void* user){};
    void (*set_target)(void* user, u8 target){};
    void (*set_command_type)(void* user, u8 type){};
    void (*set_damage_flag)(void* user, u32 mask){};
    void (*set_action_name)(void* user, i32 category, i32 id){};
    void (*set_message_mode)(void* user, u8 mode){};
    void (*dismiss_target_panels)(void* user){};
    void (*increment_command_count)(void* user){};
    u8 (*enemy_count)(void* user){};
    u16 (*pressed_buttons)(void* user){};
    u16 (*confirm_mask)(void* user){};
    u16 (*cancel_mask)(void* user){};
    u16 (*repeated_buttons)(void* user, u16 masked){};
    void (*play_se)(void* user, u32 se_id){};
};

inline void StepEnemyTarget(Host& h, u16 trigger) noexcept {
    const i32 upper = static_cast<i32>(h.enemy_count(h.user)) + 2;
    if ((trigger & kPadRight) != 0u) {
        const i32 next = static_cast<i32>(static_cast<i8>(h.current_target(h.user))) + 1;
        h.set_target(h.user, h.target_next(h.user, h.wrap_target(h.user, upper, 3, next)));
        h.play_se(h.user, kSoundCursorMove);
    }
    if ((trigger & kPadLeft) != 0u) {
        const i32 prev = static_cast<i32>(static_cast<i8>(h.current_target(h.user))) - 1;
        h.set_target(h.user, h.target_prev(h.user, h.wrap_target(h.user, upper, 3, prev)));
        h.play_se(h.user, kSoundCursorMove);
    }
}

inline void StartTarget(Host& h) noexcept {
    h.set_target(h.user, h.target_next(h.user, 3u));
    h.set_action_name(h.user, 2, 0);
    h.set_selection_latch(h.user, 1u);
    h.reset_repeat(h.user);
    h.set_ui_step(h.user, static_cast<u8>(h.ui_step(h.user) + 1u));
}

inline void SelectTarget(Host& h) noexcept {
    const u16 held = h.pressed_buttons(h.user);
    if ((held & h.cancel_mask(h.user)) != 0u) {
        h.set_ui_step(h.user, 3u);
        return;
    }
    if ((held & h.confirm_mask(h.user)) != 0u) {
        h.set_ui_step(h.user, 2u);
        return;
    }
    StepEnemyTarget(h, h.repeated_buttons(h.user, static_cast<u16>(held & kPadDirectional)));
}

inline void Confirm(Host& h) noexcept {
    h.play_se(h.user, kSoundConfirm);
    h.set_selection_latch(h.user, 0u);
    h.set_command_type(h.user, kCommandExamine);
    h.set_damage_flag(h.user, kDamageFlagExamining);
    h.set_message_mode(h.user, 2u);
    h.set_phase(h.user, 1u, 0u);
    h.set_ui_step(h.user, 0u);
    h.increment_command_count(h.user);
}

inline void Cancel(Host& h) noexcept {
    h.play_se(h.user, kSoundCancel);
    h.dismiss_target_panels(h.user);
    h.set_selection_latch(h.user, 0u);
    h.set_phase(h.user, 2u, 0u);
    h.set_ui_step(h.user, 0u);
}

} // namespace bof3::domain::battle::examine_command
