#include <bof3/field_controls.hpp>
#include <bof3/movement_step.hpp>
#include <bof3/types.hpp>

#include "session_field.h"
#include "session_movement_step.h"

using bof3::i16;
using bof3::i8;
using bof3::u8;

static_assert(static_cast<bof3::u32>(bof3::MovementStep::Refresh::None) == SESSION_MOVEMENT_REFRESH_NONE);
static_assert(static_cast<bof3::u32>(bof3::MovementStep::Refresh::Restart) == SESSION_MOVEMENT_REFRESH_RESTART);
static_assert(static_cast<bof3::u32>(bof3::MovementStep::Refresh::Finish) == SESSION_MOVEMENT_REFRESH_FINISH);

namespace {

const bof3::MovementStep& movement_rules() {
    return session_field_controls().step_motion;
}

} // namespace

extern "C" struct MovementInitSetup session_movement_init_setup(bof3::u32 size, bof3::i32 dir_x, bof3::i32 dir_y,
                                                                bof3::i32 vz_start) {
    const auto result = movement_rules().init(static_cast<u8>(size), static_cast<i8>(dir_x), static_cast<i8>(dir_y),
                                              static_cast<i16>(vz_start));
    return {result.active ? 1 : 0, result.timer, result.span, result.param, result.counter, result.vel_z};
}

extern "C" bof3::i32 session_movement_init_is_camera(bof3::u32 owner) {
    return movement_rules().camera_owner(owner) ? 1 : 0;
}

extern "C" struct MovementVelocity session_movement_init_velocity(bof3::i32 dir_x, bof3::i32 dir_y, bof3::u32 counter,
                                                                  bof3::u32 span) {
    const auto result = movement_rules().init_velocity(static_cast<i8>(dir_x), static_cast<i8>(dir_y),
                                                       static_cast<u8>(counter), static_cast<u8>(span));
    return {result.x, result.y};
}

extern "C" struct MovementCamera session_movement_init_camera(bof3::u32 size, bof3::i32 dir_x, bof3::i32 dir_y,
                                                              bof3::i32 party_x, bof3::i32 party_y) {
    const auto result = movement_rules().init_camera(static_cast<u8>(size), static_cast<i8>(dir_x),
                                                     static_cast<i8>(dir_y), party_x, party_y);
    return {result.speed, result.height_delta, result.scroll_x, result.scroll_y};
}

extern "C" struct MovementAdvance session_movement_advance(struct MovementStepInput input) {
    bof3::MovementStep::StepInput state;
    state.pos_x = input.pos_x;
    state.pos_y = input.pos_y;
    state.pos_z = static_cast<i16>(input.pos_z);
    state.vel_x = input.vel_x;
    state.vel_y = input.vel_y;
    state.vel_z = input.vel_z;
    state.counter = static_cast<u8>(input.counter);
    state.vz_delta = static_cast<i16>(input.vz_delta);

    const auto result = movement_rules().advance(state);
    return {result.pos_x, result.pos_y, result.pos_z, result.counter, result.vel_z};
}

extern "C" struct MovementSurface session_movement_surface(struct MovementSurfaceInput input) {
    bof3::MovementStep::SurfaceInput state;
    state.vel_z = input.vel_z;
    state.height = static_cast<i16>(input.height);
    state.pos_z = static_cast<i16>(input.pos_z);
    state.start_vel_z = input.start_vel_z;
    state.landing_script = static_cast<u8>(input.landing_script);
    state.flags = static_cast<u8>(input.flags);
    state.mode = static_cast<u8>(input.mode);

    const auto result = movement_rules().surface(state);
    return {result.pos_z,           result.clamped ? 1 : 0,    result.stop ? 1 : 0,
            result.landing ? 1 : 0, result.set_mirror ? 1 : 0, result.mirror};
}

extern "C" bof3::u32 session_movement_refresh(bof3::u32 counter, bof3::u32 param) {
    return static_cast<bof3::u32>(movement_rules().refresh(static_cast<u8>(counter), static_cast<u8>(param)));
}

extern "C" struct MovementRestart session_movement_restart(bof3::u32 param, bof3::u32 scale) {
    const auto result = movement_rules().restart(static_cast<u8>(param), static_cast<u8>(scale));
    return {result.counter, result.param};
}
