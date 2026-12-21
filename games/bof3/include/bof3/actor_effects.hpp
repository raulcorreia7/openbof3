#pragma once

#include <bof3/types.hpp>

#include <vector>

namespace bof3 {

// Field actor toss and one-shot animation task rules. Decisions live in this
// policy; the transition bridge performs the packed reads and writes.
struct ActorEffects {
    struct Arc {
        i32 rise;    // 16.16 vertical speed
        i32 gravity; // 16.16 gravity subtracted each step
    };

    struct Rules {
        std::vector<Arc> arcs{
            {0x300000, 0x80000},
            {0x200000, 0x80000},
            {0x100000, 0x80000},
        };
        i32 fall_clearance{0x80};
    } rules;

    [[nodiscard]] static constexpr i16 whole_cell(i32 fixed) noexcept {
        return static_cast<i16>(static_cast<u32>(fixed) >> 16);
    }

    [[nodiscard]] static constexpr i32 wrap_add(i32 left, i32 right) noexcept {
        return static_cast<i32>(static_cast<u32>(left) + static_cast<u32>(right));
    }

    [[nodiscard]] static constexpr i32 wrap_sub(i32 left, i32 right) noexcept {
        return static_cast<i32>(static_cast<u32>(left) - static_cast<u32>(right));
    }

    [[nodiscard]] static constexpr u16 wrap_add16(u16 left, u16 right) noexcept {
        return static_cast<u16>(static_cast<u32>(left) + static_cast<u32>(right));
    }

    static constexpr u8 kActorInUseFlag = 0x01u;

    enum class TossStage : u8 { None, Start, Launch, Fall, ClearSelf };
    enum class AnimOnceStage : u8 { None, Start, Play, ClearSelf };

    [[nodiscard]] static constexpr TossStage toss_stage_for(u8 mode) noexcept {
        switch (mode) {
        case 0:
            return TossStage::Start;
        case 1:
            return TossStage::Launch;
        case 2:
            return TossStage::Fall;
        case 3:
            return TossStage::ClearSelf;
        default:
            return TossStage::None;
        }
    }

    [[nodiscard]] static constexpr AnimOnceStage anim_once_stage_for(u8 mode) noexcept {
        switch (mode) {
        case 0:
            return AnimOnceStage::Start;
        case 1:
            return AnimOnceStage::Play;
        case 2:
            return AnimOnceStage::ClearSelf;
        default:
            return AnimOnceStage::None;
        }
    }

    struct LinkedOffsetState {
        u8 index{};
        u32 slot_count{};
        bool hidden{};
        u16 screen_x{};
        i16 screen_y{};
        u8 draw_layer{};
        u16 target_screen_x{};
        i16 target_screen_y{};
        u8 target_draw_layer{};
        u8 target_flags{};
    };

    struct LinkedOffset {
        bool write{};
        u16 screen_x{};
        i16 screen_y{};
        u8 draw_layer{};
        bool clear_self{};
    };

    [[nodiscard]] static constexpr LinkedOffset apply_linked_offset(const LinkedOffsetState& state) noexcept {
        LinkedOffset result{};
        if (state.index >= state.slot_count) return result;

        if (!state.hidden) {
            result.write = true;
            result.screen_x = wrap_add16(state.target_screen_x, state.screen_x);
            result.screen_y =
                static_cast<i16>(wrap_add16(static_cast<u16>(state.target_screen_y), static_cast<u16>(state.screen_y)));
            result.draw_layer = state.draw_layer;
        }
        result.clear_self = (state.target_flags & kActorInUseFlag) == 0u;
        return result;
    }

    struct TossStartState {
        u32 leader_facing;
    };

    struct Position {
        i32 x, y, z;
    };

    struct TossStartEffects {
        void (*set_direction)(u32);
        void (*select_scene)(u32);
        void (*set_scale_flag)(u32);
        void (*set_active_flags)(u32);
        void (*set_mirror)(u32);
        void (*select_script)(u32);
        Position (*source_position)();
        void (*set_position_x)(i32);
        void (*set_position_y)(i32);
        void (*set_tint_flags)(u32);
        void (*set_position_z)(i32);
        void (*set_tint_rgb)(u32, u32, u32);
        void (*move_route)(u32, u32, u32);
        void (*launch)();
    };

    struct TossLaunchState {
        i32 x{}, y{}, z{};
        i32 vx{}, vy{}, vz{};
        i32 gravity{};
        i16 floor{};
        u8 mode{};
        u8 step{};
        bool offscreen{};
    };

    struct TossLaunchEffects {
        void (*load_arc)(i32 vz, i32 gravity, u8 mode);
        void (*set_position)(i32 x, i32 y, i32 z);
        void (*set_vertical_speed)(i32 vz);
        void (*anim_loop)();
        void (*set_draw_mode)();
    };

    struct TossFallState {
        i16 counter{};
        i16 floor{};
        u8 mode{};
        bool offscreen{};
    };

    struct Motion {
        i32 z, vz, gravity;
    };

    struct TossFallEffects {
        void (*set_mode)(u8);
        void (*play_sound)();
        Motion (*motion)();
        void (*set_position_z)(i32);
        void (*set_vertical_speed)(i32);
        void (*anim_loop)();
        void (*set_draw_mode)();
    };

    struct AnimOnceStartState {
        u32 script_section;
    };

    struct AnimOnceStartEffects {
        void (*select_scene)(u32);
        void (*set_scale_flag)(u32);
        void (*set_active_flags)(u32);
        u32 (*action_byte)();
        void (*set_mirror)(u32);
        void (*select_script)(u32);
        void (*set_mode)(u32);
    };

    struct AnimOncePlayStatus {
        u8 option_flags;
        u8 script_pc_low;
    };

    struct AnimOncePlayEffects {
        u32 (*step_once)();
        u32 (*timer)();
        void (*set_timer)(u32);
        void (*set_mode)(u32);
        AnimOncePlayStatus (*status)();
        void (*add_grid_actor)();
    };

    template <class Callbacks> static void apply_toss_start(TossStartState state, const Callbacks& effects) {
        const u32 direction = state.leader_facing & 7u;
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
        i32 vz = state.vz;
        i32 gravity = state.gravity;
        if (state.floor >= whole_cell(state.z) || state.offscreen || state.mode == 0) {
            const Arc arc = state.step < table.arcs.size() ? table.arcs[state.step] : Arc{};
            effects.load_arc(arc.rise, arc.gravity, static_cast<u8>(state.mode + 1u));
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
        const i32 counter = state.counter;
        const i32 floor = state.floor;
        if (counter >= floor + table.fall_clearance || counter < floor || state.offscreen) {
            effects.set_mode(static_cast<u8>(state.mode + 1u));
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
        const u32 packed = effects.action_byte() & 0xFFu;
        effects.set_mirror(packed >> 7);
        effects.select_script(packed & 0x7Fu);
        effects.set_mode(1);
    }

    template <class Callbacks> static void apply_anim_once_play(const Callbacks& effects) {
        if ((effects.step_once() & 0xFFu) != 0u) {
            const u32 remaining = (effects.timer() - 1u) & 0xFFu;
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

    TossStage (*toss_stage)(u8 mode) noexcept = [](u8 mode) noexcept { return toss_stage_for(mode); };

    AnimOnceStage (*anim_once_stage)(u8 mode) noexcept = [](u8 mode) noexcept { return anim_once_stage_for(mode); };

    LinkedOffset (*linked_offset)(const LinkedOffsetState& state) noexcept =
        [](const LinkedOffsetState& state) noexcept { return apply_linked_offset(state); };

    [[nodiscard]] bool valid() const noexcept {
        return toss_start && toss_launch && toss_fall && anim_once_start && anim_once_play && toss_stage &&
               anim_once_stage && linked_offset;
    }
};

} // namespace bof3
