#pragma once

#include <cstdint>
#include <vector>

namespace bof3 {

// Field actor toss and one-shot animation task rules. Decisions live in this
// policy; the transition bridge performs the packed reads and writes.
struct ActorEffects {
    struct Arc {
        std::int32_t rise;    // 16.16 vertical speed
        std::int32_t gravity; // 16.16 gravity subtracted each step
    };

    struct Rules {
        std::vector<Arc> arcs{
            {0x300000, 0x80000},
            {0x200000, 0x80000},
            {0x100000, 0x80000},
        };
        int fall_clearance{0x80};
    } rules;

    [[nodiscard]] static constexpr std::int16_t whole_cell(std::int32_t fixed) noexcept {
        return static_cast<std::int16_t>(static_cast<std::uint32_t>(fixed) >> 16);
    }

    [[nodiscard]] static constexpr std::int32_t wrap_add(std::int32_t left, std::int32_t right) noexcept {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right));
    }

    [[nodiscard]] static constexpr std::int32_t wrap_sub(std::int32_t left, std::int32_t right) noexcept {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) - static_cast<std::uint32_t>(right));
    }

    struct TossStartState {
        unsigned leader_facing;
    };

    struct Position {
        std::int32_t x, y, z;
    };

    struct TossStartEffects {
        void (*set_direction)(unsigned);
        void (*select_scene)(unsigned);
        void (*set_scale_flag)(unsigned);
        void (*set_active_flags)(unsigned);
        void (*set_mirror)(unsigned);
        void (*select_script)(unsigned);
        Position (*source_position)();
        void (*set_position_x)(std::int32_t);
        void (*set_position_y)(std::int32_t);
        void (*set_tint_flags)(unsigned);
        void (*set_position_z)(std::int32_t);
        void (*set_tint_rgb)(unsigned, unsigned, unsigned);
        void (*move_route)(unsigned, unsigned, unsigned);
        void (*launch)();
    };

    struct TossLaunchState {
        std::int32_t x, y, z;
        std::int32_t vx, vy, vz;
        std::int32_t gravity;
        std::int16_t floor;
        std::uint8_t mode;
        std::uint8_t step;
        bool offscreen;
    };

    struct TossLaunchEffects {
        void (*load_arc)(std::int32_t vz, std::int32_t gravity, std::uint8_t mode);
        void (*set_position)(std::int32_t x, std::int32_t y, std::int32_t z);
        void (*set_vertical_speed)(std::int32_t vz);
        void (*anim_loop)();
        void (*set_draw_mode)();
    };

    struct TossFallState {
        std::int16_t counter;
        std::int16_t floor;
        std::uint8_t mode;
        bool offscreen;
    };

    struct Motion {
        std::int32_t z, vz, gravity;
    };

    struct TossFallEffects {
        void (*set_mode)(std::uint8_t);
        void (*play_sound)();
        Motion (*motion)();
        void (*set_position_z)(std::int32_t);
        void (*set_vertical_speed)(std::int32_t);
        void (*anim_loop)();
        void (*set_draw_mode)();
    };

    struct AnimOnceStartState {
        unsigned script_section;
    };

    struct AnimOnceStartEffects {
        void (*select_scene)(unsigned);
        void (*set_scale_flag)(unsigned);
        void (*set_active_flags)(unsigned);
        unsigned (*action_byte)();
        void (*set_mirror)(unsigned);
        void (*select_script)(unsigned);
        void (*set_mode)(unsigned);
    };

    struct AnimOncePlayStatus {
        std::uint8_t option_flags;
        std::uint8_t script_pc_low;
    };

    struct AnimOncePlayEffects {
        unsigned (*step_once)();
        unsigned (*timer)();
        void (*set_timer)(unsigned);
        void (*set_mode)(unsigned);
        AnimOncePlayStatus (*status)();
        void (*add_grid_actor)();
    };

    template <class Callbacks> static void apply_toss_start(TossStartState state, const Callbacks& effects) {
        const unsigned direction = state.leader_facing & 7u;
        effects.set_direction(direction);
        effects.select_scene(0x18);
        effects.set_scale_flag(0);
        effects.set_active_flags(0);
        effects.set_mirror(0);
        effects.select_script(8);
        const Position source = effects.source_position();
        effects.set_position_x(source.x);
        effects.set_position_y(source.y);
        effects.set_tint_flags(0);
        effects.set_position_z(source.z);
        effects.set_tint_rgb(0, 0, 0);
        effects.move_route(3, 0, direction);
        effects.launch();
    }

    template <class Callbacks>
    static void apply_toss_launch(const Rules& table, const TossLaunchState& state, const Callbacks& effects) {
        std::int32_t vz = state.vz;
        std::int32_t gravity = state.gravity;
        if (state.floor >= whole_cell(state.z) || state.offscreen || state.mode == 0) {
            const Arc arc = state.step < table.arcs.size() ? table.arcs[state.step] : Arc{};
            effects.load_arc(arc.rise, arc.gravity, static_cast<std::uint8_t>(state.mode + 1u));
            vz = arc.rise;
            gravity = arc.gravity;
        }
        effects.set_position(wrap_add(state.x, state.vx), wrap_add(state.y, state.vy), wrap_add(state.z, vz));
        effects.set_vertical_speed(wrap_sub(vz, gravity));
        effects.anim_loop();
        effects.set_draw_mode();
    }

    template <class Callbacks>
    static void apply_toss_fall(const Rules& table, TossFallState state, const Callbacks& effects) {
        const int counter = state.counter;
        const int floor = state.floor;
        if (counter >= floor + table.fall_clearance || counter < floor || state.offscreen) {
            effects.set_mode(static_cast<std::uint8_t>(state.mode + 1u));
            effects.play_sound();
        }
        const Motion motion = effects.motion();
        effects.set_position_z(wrap_add(motion.z, motion.vz));
        effects.set_vertical_speed(wrap_sub(motion.vz, motion.gravity));
        effects.anim_loop();
        effects.set_draw_mode();
    }

    template <class Callbacks> static void apply_anim_once_start(AnimOnceStartState state, const Callbacks& effects) {
        effects.select_scene(state.script_section);
        effects.set_scale_flag(1);
        effects.set_active_flags(0);
        const unsigned packed = effects.action_byte() & 0xFFu;
        effects.set_mirror(packed >> 7);
        effects.select_script(packed & 0x7Fu);
        effects.set_mode(1);
    }

    template <class Callbacks> static void apply_anim_once_play(const Callbacks& effects) {
        if ((effects.step_once() & 0xFFu) != 0u) {
            const unsigned remaining = (effects.timer() - 1u) & 0xFFu;
            effects.set_timer(remaining);
            if (remaining == 0u) effects.set_mode(2);
        }
        const AnimOncePlayStatus status = effects.status();
        if (status.option_flags != 0u && status.option_flags == status.script_pc_low) effects.set_mode(2);
        effects.add_grid_actor();
    }

    void (*toss_start)(TossStartState, const TossStartEffects&) =
        [](TossStartState state, const TossStartEffects& effects) { apply_toss_start(state, effects); };

    void (*toss_launch)(const Rules& rules, const TossLaunchState& state, const TossLaunchEffects& effects) =
        [](const Rules& table, const TossLaunchState& state, const TossLaunchEffects& effects) {
            apply_toss_launch(table, state, effects);
        };

    void (*toss_fall)(const Rules& rules, TossFallState state, const TossFallEffects& effects) =
        [](const Rules& table, TossFallState state, const TossFallEffects& effects) {
            apply_toss_fall(table, state, effects);
        };

    void (*anim_once_start)(AnimOnceStartState state, const AnimOnceStartEffects& effects) =
        [](AnimOnceStartState state, const AnimOnceStartEffects& effects) { apply_anim_once_start(state, effects); };

    void (*anim_once_play)(const AnimOncePlayEffects& effects) = [](const AnimOncePlayEffects& effects) {
        apply_anim_once_play(effects);
    };

    [[nodiscard]] bool valid() const noexcept {
        return toss_start && toss_launch && toss_fall && anim_once_start && anim_once_play;
    }
};

} // namespace bof3
