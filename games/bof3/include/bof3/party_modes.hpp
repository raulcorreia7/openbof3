#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace bof3 {

// Per-world field party frame scheduling and mode handlers: leader switching,
// field menu handoff, battle gathering and personal-action updates.
struct PartyModes {
    struct Offset {
        int x, y;
    };

    struct FrameEffects {
        void (*gather)();
        unsigned (*party_size)();
        bool (*locked)(unsigned slot);
        void (*update_leader)();
        void (*update_follower)(unsigned slot);
    };

    enum class SwitchStep : std::uint8_t { Gather, SpinDarken, PlaceMembers, SpinRestore, End };

    struct Camera {
        double x, y;
        int height;
    };

    struct SwitchEffects {
        unsigned (*party_size)();
        unsigned (*leader_facing)();
        double (*leader_x)();
        double (*leader_y)();
        int (*leader_height)();
        bool (*leader_on_map)();
        unsigned (*saved_flags)();
        void (*select_member)(unsigned slot);
        void (*select_leader)(bool reset_state);
        unsigned (*member_mode)(unsigned slot);
        unsigned (*member_width)(unsigned slot);
        unsigned (*member_facing)(unsigned slot);
        int (*member_tint)(unsigned slot);
        int (*read_height)(double x, double y);
        bool (*probe_spot)(double x, double y, unsigned width, int height);
        void (*stage_xy)(double x, double y);
        void (*stage_height)(int height);
        double (*staged_x)();
        double (*staged_y)();
        unsigned (*save_and_clear_timer)();
        void (*restore_timer)(unsigned saved);
        void (*mark_switching)(unsigned slot);
        void (*advance_step)();
        void (*set_step)(unsigned step);
        unsigned (*spin_leader)(int delta);
        unsigned (*leader_timer)();
        void (*set_member_tint)(unsigned slot, int level);
        void (*finish_member)(unsigned slot);
        void (*swap_members)(unsigned first, unsigned second);
        void (*load_member)(unsigned slot, unsigned saved_flags);
        void (*set_follower_facing)(unsigned slot, unsigned facing);
        void (*set_member_xy)(unsigned slot, double x, double y);
        void (*set_member_height)(unsigned slot, int height);
        void (*select_script)(unsigned facing);
        Camera (*camera)();
        void (*apply_camera)(unsigned speed, double target_x, double target_y, int rise, unsigned steps);
        void (*set_leader_timer)(unsigned ticks);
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
        unsigned (*party_size)(bool waiting);
        void (*prepare_follower)(unsigned slot);
        void (*clear_indicator)();
        void (*set_wait_step)();
        bool (*indicator_pending)();
        bool (*indicator_done)();
        bool (*follower_ready)(unsigned slot);
        void (*start_battle)();
    };

    struct PersonalState {
        bool follower;
        bool cancel_input;
        bool leader_busy;
        bool request_active;
        bool walk_locked;
        double x, y;
        double target_x, target_y;
        bool target_wide;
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
    int max_step_height{64};
    unsigned spin_frames{4};
    unsigned switch_camera_speed{0x20};
    double personal_range{1.5};
    double wide_personal_range{2.0};

    void (*frame)(const FrameEffects&) = [](const FrameEffects& fx) {
        fx.gather();
        if (!fx.locked(0)) fx.update_leader();
        for (unsigned slot = 1; slot < fx.party_size(); ++slot) {
            if (!fx.locked(slot)) fx.update_follower(slot);
        }
    };

    unsigned (*camera_steps)(double dx, double dy) noexcept = [](double dx, double dy) noexcept {
        const double span = std::max(std::fabs(dx), std::fabs(dy));
        return static_cast<unsigned>(std::floor(span * 8.0));
    };

    int (*camera_height_delta)(int rise, unsigned steps) noexcept = [](int rise, unsigned steps) noexcept {
        return steps ? rise / static_cast<int>(steps) : 0;
    };

    static bool test_spot(const SwitchEffects& fx, double x, double y, unsigned width, int max_step) {
        const int value = fx.read_height(x, y);
        const unsigned saved = fx.save_and_clear_timer();
        if (fx.probe_spot(x, y, width, value)) return false;
        if (std::abs(fx.leader_height() - value) <= max_step) {
            fx.stage_xy(x, y);
            fx.stage_height(fx.read_height(x, y));
            fx.restore_timer(saved);
            return true;
        }
        return false;
    }

    static bool test_path(const SwitchEffects& fx, double x, double y, unsigned width, int max_step) {
        const double lx = fx.leader_x();
        const double ly = fx.leader_y();
        const int span_x = static_cast<int>(std::floor(std::fabs(x - lx) * 2.0));
        const int span_y = static_cast<int>(std::floor(std::fabs(y - ly) * 2.0));
        const int dir_x = (std::floor(x) > std::floor(lx)) - (std::floor(x) < std::floor(lx));
        const int dir_y = (std::floor(y) > std::floor(ly)) - (std::floor(y) < std::floor(ly));
        for (int i = 0; i <= span_x; ++i) {
            const double px = fx.leader_x() + dir_x * (i * 0.5);
            const int value = fx.read_height(px, y);
            if (std::abs(fx.leader_height() - value) > max_step) return false;
            if (fx.probe_spot(px, y, width, value)) return false;
        }
        for (int i = 0; i <= span_y; ++i) {
            const double py = fx.leader_y() + dir_y * (i * 0.5);
            const int value = fx.read_height(x, py);
            if (std::abs(fx.leader_height() - value) > max_step) return false;
            if (fx.probe_spot(x, py, width, value)) return false;
        }
        return true;
    }

    // A follower tries its formation offset before falling back to the leader.
    // Probe calls can move the selected actor, so read staged coordinates after each call.
    [[nodiscard]] bool place(const SwitchEffects& fx, unsigned member, unsigned slot, unsigned facing) const {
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
                unsigned count = fx.party_size();
                const unsigned facing = fx.leader_facing();
                for (unsigned i = 0; i < count; ++i) {
                    fx.select_member(i);
                    const unsigned slot = i == 0 ? count - 1 : i - 1;
                    const bool found = rules.place(fx, i, slot, facing);
                    if (found && i != 0) fx.mark_switching(i);
                    count = fx.party_size();
                }
                fx.select_leader(false);
                for (unsigned i = 1; i < fx.party_size(); ++i) {
                    if (fx.member_mode(i) == 3) {
                        fx.advance_step();
                        return;
                    }
                }
                fx.set_step(static_cast<unsigned>(SwitchStep::End));
                return;
            }
            case SwitchStep::SpinDarken: {
                const unsigned frames = fx.spin_leader(1);
                const int limit = -static_cast<int>(frames << 5);
                for (unsigned i = 1; i < fx.party_size(); ++i) {
                    fx.select_member(i);
                    if (fx.member_mode(i) == 3 && limit < fx.member_tint(i)) fx.set_member_tint(i, limit);
                }
                fx.select_leader(false);
                if (fx.leader_timer() == rules.spin_frames) fx.advance_step();
                return;
            }
            case SwitchStep::PlaceMembers: {
                const unsigned saved = fx.saved_flags();
                unsigned prev = 0;
                for (unsigned i = 1; i < fx.party_size(); ++i) {
                    if (fx.member_mode(i) == 3) {
                        fx.swap_members(prev, i);
                        prev = i;
                    }
                }
                for (unsigned i = 0; i < fx.party_size(); ++i) {
                    if (fx.member_mode(i) != 3) continue;
                    fx.load_member(i, saved);
                    if (i != 0) fx.set_follower_facing(i, fx.leader_facing() ^ 4u);
                    (void)rules.place(fx, i, i, fx.member_facing(i));
                    const double px = fx.staged_x();
                    const double py = fx.staged_y();
                    fx.set_member_xy(i, px, py);
                    fx.set_member_height(i, fx.read_height(px, py));
                    fx.select_script(fx.member_facing(i));
                }
                fx.select_leader(true);
                const auto cam = fx.camera();
                const double lx = fx.leader_x();
                const double ly = fx.leader_y();
                const int rise = fx.leader_height() - cam.height;
                const unsigned steps = rules.camera_steps(cam.x - lx, cam.y - ly);
                fx.apply_camera(rules.switch_camera_speed, lx, ly, rise, steps);
                fx.set_leader_timer(rules.spin_frames);
                fx.advance_step();
                return;
            }
            case SwitchStep::SpinRestore: {
                const unsigned level = fx.spin_leader(-1);
                const int tint = -static_cast<int>(level << 5);
                for (unsigned i = 1; i < fx.party_size(); ++i) {
                    fx.select_member(i);
                    if (fx.member_mode(i) == 3) fx.set_member_tint(i, tint);
                }
                fx.select_leader(true);
                if (fx.leader_timer() == 0) {
                    for (unsigned i = 1; i < fx.party_size(); ++i) {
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

    void (*menu_run)(unsigned step, const MenuEffects&) = [](unsigned step, const MenuEffects& fx) {
        if (step == 0)
            fx.request_menu();
        else if (step == 1 && !fx.menu_open())
            fx.close_menu();
    };

    void (*battle_gather)(unsigned step, const BattleGatherEffects&) = [](unsigned step,
                                                                          const BattleGatherEffects& fx) {
        if (step == 0) {
            if (fx.is_random()) {
                fx.roll_preemptive();
            } else {
                const unsigned count = fx.party_size(false);
                for (unsigned i = 1; i < count; ++i) fx.prepare_follower(i);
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
        const unsigned count = fx.party_size(true);
        for (unsigned i = 1; i < count; ++i) {
            if (!fx.follower_ready(i)) return;
        }
        fx.start_battle();
    };

    void (*personal_action)(const PartyModes&, const PersonalState&, const PersonalEffects&) =
        [](const PartyModes& rules, const PersonalState& state, const PersonalEffects& fx) {
            bool cancel = state.cancel_input;
            if (state.follower) {
                const double range = state.target_wide ? rules.wide_personal_range : rules.personal_range;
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
