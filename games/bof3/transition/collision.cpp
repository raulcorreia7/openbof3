#include <bof3/field_controls.hpp>
#include <bof3/terrain.hpp>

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

using Contact = bof3::FieldContact;

Contact::Body body(int x, int y, int height, unsigned reach) noexcept {
    return {{x / kFixedScale, y / kFixedScale}, height, reach};
}

Contact::Motion motion(const CollisionActor& actor) noexcept {
    return {body(actor.x, actor.y, actor.height, actor.reach),
            {actor.dx / kFixedScale, actor.dy / kFixedScale},
            actor.ticks};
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

int session_actor_overlap(int x, int y, int height, unsigned reach, CollisionActor target) {
    const auto& field = session_field_controls();
    return field.contact.overlap(field.contact.bounds, field.path, body(x, y, height, reach), motion(target));
}

int session_actor_floor(int height, int floor) {
    return session_field_controls().contact.floor_height(height, floor);
}

int session_actor_search(int x, int y, int height, unsigned reach, CollisionSearch kind, unsigned count) {
    const auto& field = session_field_controls();
    const auto search = kind == COLLISION_PARTY    ? Contact::Search::Party
                        : kind == COLLISION_FACING ? Contact::Search::Facing
                                                   : Contact::Search::Actor;
    return field.contact.search(
        field.path, body(x, y, height, reach), search, count,
        [kind](unsigned slot) {
            const auto actor = collision_actor_at(slot, kind == COLLISION_PARTY);
            return Contact::Candidate{motion(actor), actor.active != 0, actor.self != 0, actor.hidden != 0};
        },
        collision_signal);
}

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

short session_terrain_height(int x, int y, unsigned width, unsigned height, const signed char* corners,
                             const signed char* lifts, int offset, unsigned facing, unsigned char* step) {
    const unsigned col = static_cast<unsigned>(x) >> 16;
    const unsigned row = static_cast<unsigned>(y) >> 16;
    if (col >= width || row >= height) {
        if (step) *step = 0;
        return 0;
    }
    const bool hx = (x & 0x8000) != 0;
    const bool hy = (y & 0x8000) != 0;
    // The packed map includes contiguous neighbors beyond the last column.
    // Only seam samples narrow the lifted corners back to a signed byte.
    const auto contact =
        bof3::terrain_contact(row * width + col, width, hx, hy, [=](std::size_t index, std::size_t corner) {
            const int lifted = corners[index * 4 + corner] + lifts[index] * offset;
            return static_cast<float>(hx || hy ? static_cast<std::int8_t>(lifted) : lifted) / 16.0f;
        });
    constexpr float units_per_tile = 512.0f;
    if (!step) return static_cast<short>(contact.height() * units_per_tile);
    const auto sample = contact.step(facing);
    *step = sample.is_step;
    return static_cast<short>(sample.rise_tiles * units_per_tile);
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
