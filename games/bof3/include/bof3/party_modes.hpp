#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace bof3 {

// Per-world field party frame scheduling and mode handlers: leader switching,
// field menu handoff, battle gathering and personal-action updates.
struct PartyModes {
    struct Offset {
        i32 x, y;
    };

    struct FrameEffects {
        void (*gather)();
        u32 (*party_size)();
        bool (*locked)(u32 slot);
        void (*update_leader)();
        void (*update_follower)(u32 slot);
    };

    enum class SwitchStep : u8 { Gather, SpinDarken, PlaceMembers, SpinRestore, End };

    struct Camera {
        f64 x, y;
        i32 height;
    };

    struct SwitchEffects {
        u32 (*party_size)();
        u32 (*leader_facing)();
        f64 (*leader_x)();
        f64 (*leader_y)();
        i32 (*leader_height)();
        bool (*leader_on_map)();
        u32 (*saved_flags)();
        void (*select_member)(u32 slot);
        void (*select_leader)(bool reset_state);
        u32 (*member_mode)(u32 slot);
        u32 (*member_width)(u32 slot);
        u32 (*member_facing)(u32 slot);
        i32 (*member_tint)(u32 slot);
        i32 (*read_height)(f64 x, f64 y);
        bool (*probe_spot)(f64 x, f64 y, u32 width, i32 height);
        void (*stage_xy)(f64 x, f64 y);
        void (*stage_height)(i32 height);
        f64 (*staged_x)();
        f64 (*staged_y)();
        u32 (*save_and_clear_timer)();
        void (*restore_timer)(u32 saved);
        void (*mark_switching)(u32 slot);
        void (*advance_step)();
        void (*set_step)(u32 step);
        u32 (*spin_leader)(i32 delta);
        u32 (*leader_timer)();
        void (*set_member_tint)(u32 slot, i32 level);
        void (*finish_member)(u32 slot);
        void (*swap_members)(u32 first, u32 second);
        void (*load_member)(u32 slot, u32 saved_flags);
        void (*set_follower_facing)(u32 slot, u32 facing);
        void (*set_member_xy)(u32 slot, f64 x, f64 y);
        void (*set_member_height)(u32 slot, i32 height);
        void (*select_script)(u32 facing);
        Camera (*camera)();
        void (*apply_camera)(u32 speed, f64 target_x, f64 target_y, i32 rise, u32 steps);
        void (*set_leader_timer)(u32 ticks);
        bool (*camera_moving)();
        void (*finish_switch)();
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

    // Eight facing directions x two follower positions, in half-cells.
    static constexpr std::array<Offset, 16> default_offsets{{
        {0, 3},
        {3, 0},
        {-2, 2},
        {1, 4},
        {-3, 0},
        {0, 3},
        {-2, -2},
        {-4, 1},
        {0, -3},
        {-3, 0},
        {2, -2},
        {-1, -4},
        {3, 0},
        {0, -3},
        {2, 2},
        {4, -1},
    }};
    std::array<Offset, 16> switch_offsets{default_offsets};
    i32 max_step_height{64};
    u32 spin_frames{4};
    u32 switch_camera_speed{0x20};
    f64 personal_range{1.5};
    f64 wide_personal_range{2.0};

    void (*frame)(const FrameEffects&) = [](const FrameEffects& fx) {
        fx.gather();
        if (!fx.locked(0)) fx.update_leader();
        for (u32 slot = 1; slot < fx.party_size(); ++slot) {
            if (!fx.locked(slot)) fx.update_follower(slot);
        }
    };

    u32 (*camera_steps)(f64 dx, f64 dy) noexcept = [](f64 dx, f64 dy) noexcept {
        const f64 span = std::max(std::fabs(dx), std::fabs(dy));
        return static_cast<u32>(std::floor(span * 8.0));
    };

    i32 (*camera_height_delta)(i32 rise, u32 steps) noexcept = [](i32 rise, u32 steps) noexcept {
        return steps ? rise / static_cast<i32>(steps) : 0;
    };

    static bool test_spot(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
        const i32 value = fx.read_height(x, y);
        const u32 saved = fx.save_and_clear_timer();
        if (fx.probe_spot(x, y, width, value)) return false;
        if (std::abs(fx.leader_height() - value) <= max_step) {
            fx.stage_xy(x, y);
            fx.stage_height(fx.read_height(x, y));
            fx.restore_timer(saved);
            return true;
        }
        return false;
    }

    static bool test_path(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
        const f64 lx = fx.leader_x();
        const f64 ly = fx.leader_y();
        const i32 span_x = static_cast<i32>(std::floor(std::fabs(x - lx) * 2.0));
        const i32 span_y = static_cast<i32>(std::floor(std::fabs(y - ly) * 2.0));
        const i32 dir_x = (std::floor(x) > std::floor(lx)) - (std::floor(x) < std::floor(lx));
        const i32 dir_y = (std::floor(y) > std::floor(ly)) - (std::floor(y) < std::floor(ly));
        for (i32 i = 0; i <= span_x; ++i) {
            const f64 px = fx.leader_x() + dir_x * (i * 0.5);
            const i32 value = fx.read_height(px, y);
            if (std::abs(fx.leader_height() - value) > max_step) return false;
            if (fx.probe_spot(px, y, width, value)) return false;
        }
        for (i32 i = 0; i <= span_y; ++i) {
            const f64 py = fx.leader_y() + dir_y * (i * 0.5);
            const i32 value = fx.read_height(x, py);
            if (std::abs(fx.leader_height() - value) > max_step) return false;
            if (fx.probe_spot(x, py, width, value)) return false;
        }
        return true;
    }

    // A follower tries its formation offset before falling back to the leader.
    // Probe calls can move the selected actor, so read staged coordinates after each call.
    [[nodiscard]] bool place(const SwitchEffects& fx, u32 member, u32 slot, u32 facing) const {
        if (!fx.leader_on_map() && slot != 0) {
            const auto off = switch_offsets[(facing & 7u) * 2u + ((slot - 1u) & 1u)];
            if (test_spot(fx, fx.leader_x() + off.x * 0.5, fx.leader_y() + off.y * 0.5, fx.member_width(member),
                          max_step_height) &&
                test_path(fx, fx.staged_x(), fx.staged_y(), fx.member_width(member), max_step_height))
                return true;
        }
        return test_spot(fx, fx.leader_x(), fx.leader_y(), fx.member_width(member), max_step_height);
    }

    void (*leader_switch)(const PartyModes&, SwitchStep, const SwitchEffects&) =
        [](const PartyModes& rules, SwitchStep step, const SwitchEffects& fx) {
            switch (step) {
            case SwitchStep::Gather: {
                u32 count = fx.party_size();
                const u32 facing = fx.leader_facing();
                for (u32 i = 0; i < count; ++i) {
                    fx.select_member(i);
                    const u32 slot = i == 0 ? count - 1 : i - 1;
                    const bool found = rules.place(fx, i, slot, facing);
                    if (found && i != 0) fx.mark_switching(i);
                    count = fx.party_size();
                }
                fx.select_leader(false);
                for (u32 i = 1; i < fx.party_size(); ++i) {
                    if (fx.member_mode(i) == 3) {
                        fx.advance_step();
                        return;
                    }
                }
                fx.set_step(static_cast<u32>(SwitchStep::End));
                return;
            }
            case SwitchStep::SpinDarken: {
                const u32 frames = fx.spin_leader(1);
                const i32 limit = -static_cast<i32>(frames << 5);
                for (u32 i = 1; i < fx.party_size(); ++i) {
                    fx.select_member(i);
                    if (fx.member_mode(i) == 3 && limit < fx.member_tint(i)) fx.set_member_tint(i, limit);
                }
                fx.select_leader(false);
                if (fx.leader_timer() == rules.spin_frames) fx.advance_step();
                return;
            }
            case SwitchStep::PlaceMembers: {
                const u32 saved = fx.saved_flags();
                u32 prev = 0;
                for (u32 i = 1; i < fx.party_size(); ++i) {
                    if (fx.member_mode(i) == 3) {
                        fx.swap_members(prev, i);
                        prev = i;
                    }
                }
                for (u32 i = 0; i < fx.party_size(); ++i) {
                    if (fx.member_mode(i) != 3) continue;
                    fx.load_member(i, saved);
                    if (i != 0) fx.set_follower_facing(i, fx.leader_facing() ^ 4u);
                    (void)rules.place(fx, i, i, fx.member_facing(i));
                    const f64 px = fx.staged_x();
                    const f64 py = fx.staged_y();
                    fx.set_member_xy(i, px, py);
                    fx.set_member_height(i, fx.read_height(px, py));
                    fx.select_script(fx.member_facing(i));
                }
                fx.select_leader(true);
                const auto cam = fx.camera();
                const f64 lx = fx.leader_x();
                const f64 ly = fx.leader_y();
                const i32 rise = fx.leader_height() - cam.height;
                const u32 steps = rules.camera_steps(cam.x - lx, cam.y - ly);
                fx.apply_camera(rules.switch_camera_speed, lx, ly, rise, steps);
                fx.set_leader_timer(rules.spin_frames);
                fx.advance_step();
                return;
            }
            case SwitchStep::SpinRestore: {
                const u32 level = fx.spin_leader(-1);
                const i32 tint = -static_cast<i32>(level << 5);
                for (u32 i = 1; i < fx.party_size(); ++i) {
                    fx.select_member(i);
                    if (fx.member_mode(i) == 3) fx.set_member_tint(i, tint);
                }
                fx.select_leader(true);
                if (fx.leader_timer() == 0) {
                    for (u32 i = 1; i < fx.party_size(); ++i) {
                        fx.select_member(i);
                        if (fx.member_mode(i) == 3) fx.finish_member(i);
                    }
                    fx.select_leader(false);
                    fx.advance_step();
                }
                return;
            }
            case SwitchStep::End:
                if (!fx.camera_moving()) fx.finish_switch();
                return;
            }
        };

    void (*menu_run)(u32 step, const MenuEffects&) = [](u32 step, const MenuEffects& fx) {
        if (step == 0)
            fx.request_menu();
        else if (step == 1 && !fx.menu_open())
            fx.close_menu();
    };

    void (*battle_gather)(u32 step, const BattleGatherEffects&) = [](u32 step, const BattleGatherEffects& fx) {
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
    };

    void (*personal_action)(const PartyModes&, const PersonalState&, const PersonalEffects&) =
        [](const PartyModes& rules, const PersonalState& state, const PersonalEffects& fx) {
            bool cancel = state.cancel_input;
            if (state.follower) {
                const f64 range = state.target_wide ? rules.wide_personal_range : rules.personal_range;
                const bool far =
                    std::fabs(state.x - state.target_x) > range || std::fabs(state.y - state.target_y) > range;
                cancel = state.walk_locked || state.leader_busy || state.request_active || far;
            }
            if (cancel)
                fx.clear_mode();
            else
                fx.run_handler();
            if (fx.mode_cleared()) fx.finish();
        };

    bool (*follower_resume)(bool active) noexcept = [](bool active) noexcept { return !active; };

    [[nodiscard]] bool valid() const noexcept {
        return frame && camera_steps && camera_height_delta && leader_switch && menu_run && battle_gather &&
               personal_action && follower_resume;
    }
};

} // namespace bof3
