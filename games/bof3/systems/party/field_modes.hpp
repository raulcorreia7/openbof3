#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3::party_modes {

struct FrameEffects {
    void (*gather)();
    u32 (*party_size)();
    bool (*locked)(u32 slot);
    void (*update_leader)();
    void (*update_follower)(u32 slot);
};

struct MenuEffects {
    void (*request_menu)();
    bool (*menu_open)();
    void (*close_menu)();
};

struct BattleGatherEffects {
    bool (*is_random)();
    void (*roll_preemptive)();
    u32 (*party_size)(bool waiting);
    void (*prepare_follower)(u32 slot);
    void (*clear_indicator)();
    void (*set_wait_step)();
    bool (*indicator_pending)();
    bool (*indicator_done)();
    bool (*follower_ready)(u32 slot);
    void (*start_battle)();
};

struct PersonalState {
    bool follower{};
    bool cancel_input{};
    bool leader_busy{};
    bool request_active{};
    bool walk_locked{};
    f64 x{}, y{};
    f64 target_x{}, target_y{};
    bool target_wide{};
};

struct PersonalEffects {
    void (*clear_mode)();
    void (*run_handler)();
    bool (*mode_cleared)();
    void (*finish)();
};

void RunFrame(const FrameEffects& fx);
void RunMenu(u32 step, const MenuEffects& fx);
void RunBattleGather(u32 step, const BattleGatherEffects& fx);
void RunPersonalAction(f64 personal_range, f64 wide_personal_range, const PersonalState& state,
                       const PersonalEffects& fx);
[[nodiscard]] bool CanFollowerResume(bool active) noexcept;

} // namespace bof3::party_modes
