#include <bof3/field_controls.hpp>

#include "session_actor_turn.h"
#include "session_field.h"

#include <cstdint>

namespace {

const bof3::ActorTurn& actor_turn_rules() {
    return session_field_controls().turning;
}

bof3::ActorTurn::Ramp to_rules(const SessionActorTurnRamp& ramp) noexcept {
    return {ramp.flags,
            static_cast<std::int8_t>(ramp.frames_xy),
            static_cast<std::int8_t>(ramp.frames_z),
            ramp.unk_03,
            {ramp.dx, ramp.dy, ramp.dz}};
}

SessionActorTurnRamp to_session(const bof3::ActorTurn::Ramp& ramp) noexcept {
    return {ramp.flags,
            static_cast<signed char>(ramp.frames_xy),
            static_cast<signed char>(ramp.frames_z),
            ramp.unk_03,
            ramp.delta.x,
            ramp.delta.y,
            ramp.delta.z};
}

} // namespace

int session_actor_turn_ramp_active(unsigned mode) {
    return actor_turn_rules().ramp_active(mode) ? 1 : 0;
}

SessionActorTurnRamp session_actor_turn_clear(SessionActorTurnRamp ramp) {
    return to_session(actor_turn_rules().clear(to_rules(ramp)));
}

SessionActorTurnStep session_actor_turn_step(SessionActorTurnRamp ramp) {
    const auto result = actor_turn_rules().step(to_rules(ramp));
    return {to_session(result.ramp), result.step_xy ? 1 : 0, result.step_z ? 1 : 0};
}

SessionActorTurnRandom session_actor_turn_random(unsigned direction, unsigned roll) {
    const auto result = actor_turn_rules().random(direction, roll);
    return {result.direction, result.changed ? 1 : 0};
}
