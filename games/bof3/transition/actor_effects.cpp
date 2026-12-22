#include <bof3/domain/field/actor_effects_policy.hpp>
#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "session_actor_effects.h"
#include "session_field.h"

using bof3::i16;
using bof3::i32;
using bof3::u16;
using bof3::u8;

namespace {

using Effects = bof3::ActorEffects;

} // namespace

void session_actor_toss_start(void) {
    const auto& policy = session_field_controls().effects;
    const Effects::TossStartEffects effects{
        toss_set_direction,
        toss_select_scene,
        toss_set_scale_flag,
        toss_set_active_flags,
        toss_set_mirror,
        toss_select_script,
        [] {
            const TossPosition source = toss_source_position();
            return Effects::Position{source.x, source.y, source.z};
        },
        [](i32 value) { toss_set_position_x(static_cast<bof3::i32>(value)); },
        [](i32 value) { toss_set_position_y(static_cast<bof3::i32>(value)); },
        toss_set_tint_flags,
        [](i32 value) { toss_set_position_z(static_cast<bof3::i32>(value)); },
        toss_set_tint_rgb,
        toss_move_route,
        toss_launch,
    };
    policy.toss_start({toss_leader_facing()}, effects);
}

void session_actor_toss_launch(void) {
    const auto& policy = session_field_controls().effects;
    const TossLaunchState raw = toss_launch_state();
    const Effects::TossLaunchState state{
        raw.x,
        raw.y,
        raw.z,
        raw.vx,
        raw.vy,
        raw.vz,
        raw.gravity,
        static_cast<i16>(raw.floor),
        static_cast<u8>(raw.mode),
        static_cast<u8>(raw.step),
        raw.offscreen != 0,
    };
    const Effects::TossLaunchEffects effects{
        [](i32 vz, i32 gravity, u8 mode) {
            toss_load_arc(static_cast<bof3::i32>(vz), static_cast<bof3::i32>(gravity), static_cast<bof3::u32>(mode));
        },
        [](i32 x, i32 y, i32 z) {
            toss_set_position(static_cast<bof3::i32>(x), static_cast<bof3::i32>(y), static_cast<bof3::i32>(z));
        },
        [](i32 vz) { toss_set_vertical_speed(static_cast<bof3::i32>(vz)); },
        toss_anim_loop,
        toss_set_draw_mode,
    };
    policy.toss_launch(policy.rules, state, effects);
}

void session_actor_toss_fall(void) {
    const auto& policy = session_field_controls().effects;
    const TossFallState raw = toss_fall_state();
    const Effects::TossFallState state{
        static_cast<i16>(raw.counter),
        static_cast<i16>(raw.floor),
        static_cast<u8>(raw.mode),
        raw.offscreen != 0,
    };
    const Effects::TossFallEffects effects{
        [](u8 mode) { toss_set_mode(static_cast<bof3::u32>(mode)); },
        toss_play_fall_sound,
        [] {
            const TossMotion motion = toss_motion();
            return Effects::Motion{motion.z, motion.vz, motion.gravity};
        },
        [](i32 z) { toss_set_position_z(static_cast<bof3::i32>(z)); },
        [](i32 vz) { toss_set_vertical_speed(static_cast<bof3::i32>(vz)); },
        toss_anim_loop,
        toss_set_draw_mode,
    };
    policy.toss_fall(policy.rules, state, effects);
}

void session_actor_anim_once_start(void) {
    const auto& policy = session_field_controls().effects;
    const Effects::AnimOnceStartEffects effects{
        anim_once_select_scene, anim_once_set_scale_flag, anim_once_set_active_flags, anim_once_action_byte,
        anim_once_set_mirror,   anim_once_select_script,  anim_once_set_mode,
    };
    policy.anim_once_start({anim_once_script_section()}, effects);
}

void session_actor_anim_once_play(void) {
    const auto& policy = session_field_controls().effects;
    const Effects::AnimOncePlayEffects effects{
        anim_once_step_once,
        anim_once_timer,
        anim_once_set_timer,
        anim_once_set_mode,
        [] {
            const AnimOncePlayStatus status = anim_once_status();
            return Effects::AnimOncePlayStatus{static_cast<u8>(status.option_flags),
                                               static_cast<u8>(status.script_pc_low)};
        },
        anim_once_add_grid_actor,
    };
    policy.anim_once_play(effects);
}

enum SessionTossStage session_actor_toss_stage(bof3::u32 mode) {
    const auto& policy = session_field_controls().effects;
    switch (policy.toss_stage(static_cast<u8>(mode))) {
    case Effects::TossStage::Start:
        return SESSION_TOSS_START;
    case Effects::TossStage::Launch:
        return SESSION_TOSS_LAUNCH;
    case Effects::TossStage::Fall:
        return SESSION_TOSS_FALL;
    case Effects::TossStage::ClearSelf:
        return SESSION_TOSS_CLEAR_SELF;
    case Effects::TossStage::None:
        return SESSION_TOSS_NONE;
    }
    return SESSION_TOSS_NONE;
}

enum SessionAnimOnceStage session_actor_anim_once_stage(bof3::u32 mode) {
    const auto& policy = session_field_controls().effects;
    switch (policy.anim_once_stage(static_cast<u8>(mode))) {
    case Effects::AnimOnceStage::Start:
        return SESSION_ANIM_ONCE_START;
    case Effects::AnimOnceStage::Play:
        return SESSION_ANIM_ONCE_PLAY;
    case Effects::AnimOnceStage::ClearSelf:
        return SESSION_ANIM_ONCE_CLEAR_SELF;
    case Effects::AnimOnceStage::None:
        return SESSION_ANIM_ONCE_NONE;
    }
    return SESSION_ANIM_ONCE_NONE;
}

struct LinkedOffsetResult session_actor_apply_linked_offset(struct LinkedOffset raw) {
    const auto& policy = session_field_controls().effects;
    const Effects::LinkedOffsetState state{
        static_cast<u8>(raw.index),
        raw.slot_count,
        raw.hidden != 0,
        static_cast<u16>(raw.screen_x),
        static_cast<i16>(raw.screen_y),
        static_cast<u8>(raw.draw_layer),
        static_cast<u16>(raw.target_screen_x),
        static_cast<i16>(raw.target_screen_y),
        static_cast<u8>(raw.target_draw_layer),
        static_cast<u8>(raw.target_flags),
    };
    const Effects::LinkedOffset result = policy.linked_offset(state);
    return {result.write ? 1 : 0, static_cast<bof3::u32>(result.screen_x), static_cast<bof3::i32>(result.screen_y),
            static_cast<bof3::u32>(result.draw_layer), result.clear_self ? 1 : 0};
}
