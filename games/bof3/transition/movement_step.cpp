#include <bof3/field_controls.hpp>
#include <bof3/movement_step.hpp>

#include "session_field.h"
#include "session_movement_step.h"

static_assert(static_cast<unsigned>(bof3::MovementStep::Refresh::None) == SESSION_MOVEMENT_REFRESH_NONE);
static_assert(static_cast<unsigned>(bof3::MovementStep::Refresh::Restart) == SESSION_MOVEMENT_REFRESH_RESTART);
static_assert(static_cast<unsigned>(bof3::MovementStep::Refresh::Finish) == SESSION_MOVEMENT_REFRESH_FINISH);

namespace {

const bof3::MovementStep& movement_rules() {
    return session_field_controls().step_motion;
}

} // namespace

extern "C" struct MovementInitSetup session_movement_init_setup(unsigned size, int dir_x, int dir_y, int vz_start) {
    const auto result = movement_rules().init(static_cast<std::uint8_t>(size), static_cast<std::int8_t>(dir_x),
                                              static_cast<std::int8_t>(dir_y), static_cast<std::int16_t>(vz_start));
    return {result.active ? 1 : 0, result.timer, result.span, result.param, result.counter, result.vel_z};
}

extern "C" int session_movement_init_is_camera(unsigned owner) {
    return movement_rules().camera_owner(owner) ? 1 : 0;
}

extern "C" struct MovementVelocity session_movement_init_velocity(int dir_x, int dir_y, unsigned counter,
                                                                  unsigned span) {
    const auto result =
        movement_rules().init_velocity(static_cast<std::int8_t>(dir_x), static_cast<std::int8_t>(dir_y),
                                       static_cast<std::uint8_t>(counter), static_cast<std::uint8_t>(span));
    return {result.x, result.y};
}

extern "C" struct MovementCamera session_movement_init_camera(unsigned size, int dir_x, int dir_y, int party_x,
                                                              int party_y) {
    const auto result = movement_rules().init_camera(static_cast<std::uint8_t>(size), static_cast<std::int8_t>(dir_x),
                                                     static_cast<std::int8_t>(dir_y), party_x, party_y);
    return {result.speed, result.height_delta, result.scroll_x, result.scroll_y};
}

extern "C" struct MovementAdvance session_movement_advance(struct MovementStepInput input) {
    bof3::MovementStep::StepInput state;
    state.pos_x = input.pos_x;
    state.pos_y = input.pos_y;
    state.pos_z = static_cast<std::int16_t>(input.pos_z);
    state.vel_x = input.vel_x;
    state.vel_y = input.vel_y;
    state.vel_z = input.vel_z;
    state.counter = static_cast<std::uint8_t>(input.counter);
    state.vz_delta = static_cast<std::int16_t>(input.vz_delta);

    const auto result = movement_rules().advance(state);
    return {result.pos_x, result.pos_y, result.pos_z, result.counter, result.vel_z};
}

extern "C" struct MovementSurface session_movement_surface(struct MovementSurfaceInput input) {
    bof3::MovementStep::SurfaceInput state;
    state.vel_z = input.vel_z;
    state.height = static_cast<std::int16_t>(input.height);
    state.pos_z = static_cast<std::int16_t>(input.pos_z);
    state.start_vel_z = input.start_vel_z;
    state.landing_script = static_cast<std::uint8_t>(input.landing_script);
    state.flags = static_cast<std::uint8_t>(input.flags);
    state.mode = static_cast<std::uint8_t>(input.mode);

    const auto result = movement_rules().surface(state);
    return {result.pos_z,           result.clamped ? 1 : 0,    result.stop ? 1 : 0,
            result.landing ? 1 : 0, result.set_mirror ? 1 : 0, result.mirror};
}

extern "C" unsigned session_movement_refresh(unsigned counter, unsigned param) {
    return static_cast<unsigned>(
        movement_rules().refresh(static_cast<std::uint8_t>(counter), static_cast<std::uint8_t>(param)));
}

extern "C" struct MovementRestart session_movement_restart(unsigned param, unsigned scale) {
    const auto result = movement_rules().restart(static_cast<std::uint8_t>(param), static_cast<std::uint8_t>(scale));
    return {result.counter, result.param};
}
