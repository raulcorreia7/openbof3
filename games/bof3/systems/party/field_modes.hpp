#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cmath>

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

inline void RunFrame(const FrameEffects& fx) {
    fx.gather();
    if (!fx.locked(0)) fx.update_leader();
    for (u32 slot = 1; slot < fx.party_size(); ++slot) {
        if (!fx.locked(slot)) fx.update_follower(slot);
    }
}

inline void RunMenu(u32 step, const MenuEffects& fx) {
    if (step == 0)
        fx.request_menu();
    else if (step == 1 && !fx.menu_open())
        fx.close_menu();
}

inline void RunBattleGather(u32 step, const BattleGatherEffects& fx) {
    if (step == 0) {
        if (fx.is_random()) {
            fx.roll_preemptive();
        } else {
            const u32 count = fx.party_size(false);
            for (u32 i = 1; i < count; ++i) fx.prepare_follower(i);
            fx.clear_indicator();
        }
        fx.set_wait_step();
        return;
    }
    if (step != 1) return;
    if (fx.indicator_pending()) {
        if (fx.indicator_done()) fx.clear_indicator();
        return;
    }
    const u32 count = fx.party_size(true);
    for (u32 i = 1; i < count; ++i) {
        if (!fx.follower_ready(i)) return;
    }
    fx.start_battle();
}

inline void RunPersonalAction(f64 personal_range, f64 wide_personal_range, const PersonalState& state,
                              const PersonalEffects& fx) {
    bool cancel = state.cancel_input;
    if (state.follower) {
        const f64 range = state.target_wide ? wide_personal_range : personal_range;
        const bool far = std::fabs(state.x - state.target_x) > range || std::fabs(state.y - state.target_y) > range;
        cancel = state.walk_locked || state.leader_busy || state.request_active || far;
    }
    if (cancel)
        fx.clear_mode();
    else
        fx.run_handler();
    if (fx.mode_cleared()) fx.finish();
}

[[nodiscard]] inline bool CanFollowerResume(bool active) noexcept {
    return !active;
}

} // namespace bof3::party_modes
