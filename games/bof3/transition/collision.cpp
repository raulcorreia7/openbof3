#include <bof3/field_controls.hpp>

#include "session_collision.h"
#include "session_field.h"

#include <cstdint>

namespace {
constexpr double kFixedScale = 65536.0;

constexpr bof3::WalkCells::Kind decode_cell_kind(unsigned code) noexcept {
    switch (code & 0xf0u) {
    case 0x10u: // AREA_CELL_SOLID
    case 0x30u: // AREA_CELL_COUNTER
    case 0x40u: // AREA_CELL_BLOCKED_40
    case 0x50u: // AREA_CELL_EXAMINE
    case 0xf0u: // AREA_CELL_PROP
        return bof3::WalkCells::Kind::Blocked;
    case 0x20u: // AREA_CELL_SPLIT_LAYER
        return bof3::WalkCells::Kind::Layer;
    case 0x70u: // AREA_CELL_LEDGE
        return bof3::WalkCells::Kind::Ledge;
    case 0xa0u: // AREA_CELL_EXIT
        return bof3::WalkCells::Kind::Exit;
    case 0xb0u: // AREA_CELL_LADDER
        return bof3::WalkCells::Kind::Ladder;
    case 0xc0u: // AREA_CELL_THRESHOLD
        return bof3::WalkCells::Kind::Threshold;
    default:
        return bof3::WalkCells::Kind::Floor;
    }
}

using Ladder = bof3::PartyLadder;
constexpr Ladder::ClimbEffects kClimbEffects{
    [] { return static_cast<Ladder::Facing>(climb_facing()); },
    climb_flip_facing,
    climb_span,
    [] { return climb_is_leader() != 0; },
    [] { return climb_can_scroll() != 0; },
    [] { return climb_anim_frame_due() != 0; },
    climb_timer,
    climb_set_timer,
    climb_counter,
    climb_set_counter,
    climb_height,
    climb_set_height,
    climb_shift_height,
    climb_floor_height,
    climb_ahead_height,
    climb_grip,
    climb_rise_step,
    [](Ladder::ClimbStep step) { climb_set_step(static_cast<unsigned>(step)); },
    climb_set_phase,
    climb_prepare_walk,
    climb_move,
    climb_request_anim,
    climb_select_anim,
    climb_anim_loop,
    [] { return climb_anim_step_once() != 0; },
    climb_clear_palette,
    climb_restore_palette,
    climb_scroll_advance,
    climb_scroll_walk,
    climb_finish_exit,
    climb_leave_bottom,
    climb_begin_jump_fall,
    [] { return static_cast<Ladder::ClimbInput>(climb_leader_input()); },
    [] {
        const auto guide = climb_follower_guide();
        return Ladder::FollowerGuide{guide.target_climbing != 0, guide.target_height, guide.self_height};
    },
};
} // namespace

int session_reach_separated(int from_x, int from_y, int to_x, int to_y, unsigned reach, unsigned other_reach) {
    const auto& path = session_field_controls().path;
    return path.separated({from_x / kFixedScale, from_y / kFixedScale}, {to_x / kFixedScale, to_y / kFixedScale}, reach,
                          other_reach);
}

int session_reach_footprint(int pos_x, int pos_y, unsigned reach, unsigned (*clearance)(int, int)) {
    const auto& path = session_field_controls().path;
    // The packed clearance index wraps independently of the footprint width.
    const bof3::FieldPath::Footprint size{reach, static_cast<std::uint8_t>(reach * 4u + 1u)};
    return path.footprint({pos_x / kFixedScale, pos_y / kFixedScale}, size, clearance);
}

int session_cell_blocked(unsigned cell_code) {
    return session_field_controls().cells.blocked(decode_cell_kind(cell_code));
}

int session_step_too_high(int step_flag, int height) {
    return step_flag && static_cast<std::int16_t>(height) > session_field_controls().walk.rules.max_step;
}

void session_climb_dispatch(int follower, unsigned step, unsigned phase) {
    const auto& ladder = session_field_controls().ladder;
    if (step > static_cast<unsigned>(Ladder::ClimbStep::Dismount)) return;
    ladder.climb(ladder, follower ? Ladder::ClimbMode::Follower : Ladder::ClimbMode::Leader,
                 static_cast<Ladder::ClimbStep>(step), phase, kClimbEffects);
}

void session_climb_start_grab(void) {
    const auto& ladder = session_field_controls().ladder;
    ladder.grab(ladder.rules, kClimbEffects);
}

void session_climb_mount_approach_begin(void) {
    const auto& ladder = session_field_controls().ladder;
    ladder.mount_approach_begin(ladder.rules, kClimbEffects);
}

int session_climb_mount_approach(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.mount_approach(ladder.rules, kClimbEffects);
}

int session_climb_mount_turn(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.mount_turn(ladder.rules, kClimbEffects);
}

int session_climb_mount_turn_wait(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.mount_turn_wait(ladder.rules, kClimbEffects);
}

int session_climb_mount_lower(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.mount_lower(ladder.rules, kClimbEffects);
}

void session_climb_dismount_begin(void) {
    const auto& ladder = session_field_controls().ladder;
    ladder.dismount_begin(ladder.rules, kClimbEffects);
}

int session_climb_dismount_rise(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.dismount_rise(ladder.rules, kClimbEffects);
}

int session_climb_dismount_exit_begin(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.dismount_exit_begin(ladder.rules, kClimbEffects);
}

int session_climb_dismount_exit(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.dismount_exit(ladder.rules, kClimbEffects);
}
