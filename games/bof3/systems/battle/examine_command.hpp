#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3::core::battle::examine_command {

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

void StepEnemyTarget(Host& h, u16 trigger) noexcept;
void StartTarget(Host& h) noexcept;
void SelectTarget(Host& h) noexcept;
void Confirm(Host& h) noexcept;
void Cancel(Host& h) noexcept;

} // namespace bof3::core::battle::examine_command
