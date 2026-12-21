#include <bof3/field_controls.hpp>
#include <bof3/terrain.hpp>
#include <bof3/types.hpp>

#include "session_collision.h"
#include "session_field.h"

using bof3::i16;
using bof3::i8;
using bof3::u8;
using bof3::usize;

namespace {
constexpr bof3::f64 kFixedScale = 65536.0;

constexpr bof3::WalkCells::Kind decode_cell_kind(bof3::u32 code) noexcept {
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

Contact::Body body(bof3::i32 x, bof3::i32 y, bof3::i32 height, bof3::u32 reach) noexcept {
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
    [](Ladder::ClimbStep step) { climb_set_step(static_cast<bof3::u32>(step)); },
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

bof3::i32 session_actor_overlap(bof3::i32 x, bof3::i32 y, bof3::i32 height, bof3::u32 reach, CollisionActor target) {
    const auto& field = session_field_controls();
    return field.contact.overlap(field.contact.bounds, field.path, body(x, y, height, reach), motion(target));
}

bof3::i32 session_actor_floor(bof3::i32 height, bof3::i32 floor) {
    return session_field_controls().contact.floor_height(height, floor);
}

bof3::i32 session_actor_search(bof3::i32 x, bof3::i32 y, bof3::i32 height, bof3::u32 reach, CollisionSearch kind,
                               bof3::u32 count) {
    const auto& field = session_field_controls();
    const auto search = kind == COLLISION_PARTY    ? Contact::Search::Party
                        : kind == COLLISION_FACING ? Contact::Search::Facing
                                                   : Contact::Search::Actor;
    return field.contact.search(
        field.path, body(x, y, height, reach), search, count,
        [kind](bof3::u32 slot) {
            const auto actor = collision_actor_at(slot, kind == COLLISION_PARTY);
            return Contact::Candidate{motion(actor), actor.active != 0, actor.self != 0, actor.hidden != 0};
        },
        collision_signal);
}

bof3::i32 session_reach_separated(bof3::i32 from_x, bof3::i32 from_y, bof3::i32 to_x, bof3::i32 to_y, bof3::u32 reach,
                                  bof3::u32 other_reach) {
    const auto& path = session_field_controls().path;
    return path.separated({from_x / kFixedScale, from_y / kFixedScale}, {to_x / kFixedScale, to_y / kFixedScale}, reach,
                          other_reach);
}

bof3::i32 session_reach_footprint(bof3::i32 pos_x, bof3::i32 pos_y, bof3::u32 reach,
                                  bof3::u32 (*clearance)(bof3::i32, bof3::i32)) {
    const auto& path = session_field_controls().path;
    // The packed clearance index wraps independently of the footprint width.
    const bof3::FieldPath::Footprint size{reach, static_cast<u8>(reach * 4u + 1u)};
    return path.footprint({pos_x / kFixedScale, pos_y / kFixedScale}, size, clearance);
}

bof3::i16 session_terrain_height(bof3::i32 x, bof3::i32 y, bof3::u32 width, bof3::u32 height, const bof3::i8* corners,
                                 const bof3::i8* lifts, bof3::i32 offset, bof3::u32 facing, bof3::u8* step) {
    const bof3::u32 col = static_cast<bof3::u32>(x) >> 16;
    const bof3::u32 row = static_cast<bof3::u32>(y) >> 16;
    if (col >= width || row >= height) {
        if (step) *step = 0;
        return 0;
    }
    const bool hx = (x & 0x8000) != 0;
    const bool hy = (y & 0x8000) != 0;
    // The packed map includes contiguous neighbors beyond the last column.
    // Only seam samples narrow the lifted corners back to a signed byte.
    const auto contact = bof3::terrain_contact(row * width + col, width, hx, hy, [=](usize index, usize corner) {
        const bof3::i32 lifted = corners[index * 4 + corner] + lifts[index] * offset;
        return static_cast<bof3::f32>(hx || hy ? static_cast<i8>(lifted) : lifted) / 16.0f;
    });
    constexpr bof3::f32 units_per_tile = 512.0f;
    if (!step) return static_cast<bof3::i16>(contact.height() * units_per_tile);
    const auto sample = contact.step(facing);
    *step = sample.is_step;
    return static_cast<bof3::i16>(sample.rise_tiles * units_per_tile);
}

bof3::i32 session_cell_blocked(bof3::u32 cell_code) {
    return session_field_controls().cells.blocked(decode_cell_kind(cell_code));
}

bof3::i32 session_step_too_high(bof3::i32 step_flag, bof3::i32 height) {
    return step_flag && static_cast<i16>(height) > session_field_controls().walk.rules.max_step;
}

void session_climb_dispatch(bof3::i32 follower, bof3::u32 step, bof3::u32 phase) {
    const auto& ladder = session_field_controls().ladder;
    if (step > static_cast<bof3::u32>(Ladder::ClimbStep::Dismount)) return;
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

bof3::i32 session_climb_mount_approach(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.mount_approach(ladder.rules, kClimbEffects);
}

bof3::i32 session_climb_mount_turn(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.mount_turn(ladder.rules, kClimbEffects);
}

bof3::i32 session_climb_mount_turn_wait(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.mount_turn_wait(ladder.rules, kClimbEffects);
}

bof3::i32 session_climb_mount_lower(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.mount_lower(ladder.rules, kClimbEffects);
}

void session_climb_dismount_begin(void) {
    const auto& ladder = session_field_controls().ladder;
    ladder.dismount_begin(ladder.rules, kClimbEffects);
}

bof3::i32 session_climb_dismount_rise(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.dismount_rise(ladder.rules, kClimbEffects);
}

bof3::i32 session_climb_dismount_exit_begin(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.dismount_exit_begin(ladder.rules, kClimbEffects);
}

bof3::i32 session_climb_dismount_exit(void) {
    const auto& ladder = session_field_controls().ladder;
    return ladder.dismount_exit(ladder.rules, kClimbEffects);
}
