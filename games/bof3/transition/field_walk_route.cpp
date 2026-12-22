#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "field_bridge_internal.hpp"
#include "session_actor.h"
#include "session_arrival.h"
#include "session_cell_walk.h"
#include "session_field.h"
#include "session_jump.h"
#include "session_party_walk.h"
#include "session_script_walk.h"

#include <algorithm>
#include <limits>

using bof3::i16;
using bof3::i32;
using bof3::u32;
using bof3::u8;
using bof3::transition::field_bridge::kScale;
using bof3::transition::field_bridge::project_coordinate;

using Arrival = bof3::WalkArrival;

ArrivalLanding session_arrival_land(i32 follower, i32 on_map, i32 running, u32 streak) {
    const auto& policy = session_field_controls().arrival;
    const auto member = follower ? Arrival::Member::Follower : Arrival::Member::Leader;
    const auto start = policy.land({member, on_map != 0, running != 0, streak}, policy.run_threshold);
    return {start.streak, start.regenerate, start.poison};
}

u32 session_arrival_route(i32 on_map, ArrivalProbes probes) {
    using Route = Arrival::Route;
    static_assert(static_cast<u32>(Route::Stay) == ARRIVE_STAY && static_cast<u32>(Route::Gate) == ARRIVE_GATE &&
                  static_cast<u32>(Route::Script) == ARRIVE_SCRIPT &&
                  static_cast<u32>(Route::Border) == ARRIVE_BORDER && static_cast<u32>(Route::Link) == ARRIVE_LINK &&
                  static_cast<u32>(Route::Return) == ARRIVE_RETURN && static_cast<u32>(Route::Forced) == ARRIVE_FORCED);
    // Probes may suspend or hand control to a script. Copy the callable before the first probe.
    const auto route = session_field_controls().arrival.route;
    return static_cast<u32>(route(on_map != 0, {probes.gate, probes.scripted, probes.stage_link, probes.border,
                                                probes.linked, probes.inside, probes.forced}));
}

u32 session_arrival_distance(u32 facing) {
    return session_field_controls().arrival.distance(static_cast<bof3::WalkStep::Facing>(facing));
}

i32 session_arrival_encounter(i32 on_map, i32 forced, i32 pending) {
    return session_field_controls().arrival.encounter({on_map != 0, forced != 0, pending != 0});
}

i32 session_arrival_continue(i32 scripted, i32 pending, i32 held) {
    return session_field_controls().arrival.continue_walk(scripted != 0, pending != 0, held != 0);
}

i32 session_arrival_rest(i32 moving, i32 walking) {
    return session_field_controls().arrival.rest(moving != 0, walking != 0);
}

using Dispatch = bof3::PartyWalk;
using Intent = Dispatch::Intent;
using Move = Dispatch::Action;
static_assert(static_cast<u32>(Intent::Wait) == WALK_WAIT && static_cast<u32>(Intent::TryStep) == WALK_TRY_STEP &&
              static_cast<u32>(Intent::Turn) == WALK_TURN && static_cast<u32>(Intent::Release) == WALK_RELEASE &&
              static_cast<u32>(Intent::Camera) == WALK_CAMERA && static_cast<u32>(Intent::Gather) == WALK_GATHER &&
              static_cast<u32>(Intent::Observe) == WALK_OBSERVE);
static_assert(static_cast<u32>(Move::Walk) == WALK_ADVANCE && static_cast<u32>(Move::Blocked) == WALK_BLOCKED &&
              static_cast<u32>(Move::Ladder) == WALK_LADDER && static_cast<u32>(Move::Passage) == WALK_PASSAGE &&
              static_cast<u32>(Move::Exit) == WALK_EXIT && static_cast<u32>(Move::Jump) == WALK_JUMP &&
              static_cast<u32>(Move::Climb) == WALK_CLIMB && static_cast<u32>(Move::Interrupted) == WALK_INTERRUPTED);

u32 party_walk_leader(i32 locked, i32 (*request)(u32), i32 (*turning)(), i32 (*input)()) {
    const auto choose = session_field_controls().party_walk.leader;
    return static_cast<u32>(choose(locked != 0, {request, turning, input}));
}

u32 party_walk_follower(i32 camera, i32 gathering, i32 busy, i32 (*request)(u32), i32 (*personal)(), i32 (*idle)()) {
    const auto choose = session_field_controls().party_walk.follower;
    return static_cast<u32>(choose({camera != 0, gathering != 0, busy != 0}, {request, personal, idle}));
}

u32 party_walk_move(i32 follower, u32 action) {
    // The source uses its empty byte for a scripted interruption. Unknown
    // terrain outcomes leave this tick untouched, like an already staged exit.
    if (action == std::numeric_limits<u8>::max())
        action = WALK_INTERRUPTED;
    else if (action > WALK_CLIMB)
        return WALK_EXIT;
    return static_cast<u32>(session_field_controls().party_walk.move(follower != 0, static_cast<Move>(action)));
}

i32 party_walk_ascending(u32 facing) {
    return session_field_controls().party_walk.ascending(static_cast<bof3::WalkStep::Facing>(facing));
}

i32 party_walk_clear_marker(i32 remaining, i32 (*occupied)()) {
    const auto clear = session_field_controls().party_walk.clear_marker;
    return clear(remaining, occupied);
}

i32 party_walk_marker_steps() {
    return static_cast<i32>(
        std::min<u32>(session_field_controls().party_walk.marker_steps, std::numeric_limits<i32>::max()));
}

void session_jump(u32 phase, u32 remaining) {
    using Jump = bof3::PartyJump;
    if (phase > static_cast<u32>(Jump::Phase::Land)) return;
    const auto jump = session_field_controls().jump;
    const Jump::Effects effects{jump_begin,
                                jump_animation,
                                [] {
                                    const auto input = jump_approach();
                                    return Jump::Approach{input.x / kScale, input.y / kScale, input.rate, input.size};
                                },
                                [](Jump::Flight flight) {
                                    jump_launch(project_coordinate(flight.dx, 0), project_coordinate(flight.dy, 0),
                                                static_cast<i32>(flight.rise), static_cast<i32>(flight.gravity),
                                                flight.ticks, flight.camera_speed);
                                },
                                [](bool drop, u32 ticks) { jump_travel(drop, ticks); },
                                jump_advance,
                                [] {
                                    const auto sample = jump_height();
                                    return Jump::Height{sample.position, sample.floor, sample.speed};
                                },
                                [](i32 floor, bool hard) { jump_land(floor, hard); },
                                [](bool locked) { jump_animate(locked); },
                                jump_walk,
                                jump_release};
    jump.update(jump.rules, static_cast<Jump::Phase>(phase), remaining, effects);
}

i32 script_walk_align(i32 coordinate) {
    return project_coordinate(session_field_controls().script_walk.align(coordinate / kScale), coordinate);
}

u32 script_walk_record(u32 flags, i32 blocked, i32 locked, i32 moving) {
    using Action = bof3::ScriptWalk::Action;
    const auto action =
        session_field_controls().script_walk.interpret({(flags & 8) != 0, (flags & 32) != 0, blocked != 0, locked != 0,
                                                        (flags & 2) != 0, (flags & 4) != 0, moving != 0});
    switch (action) {
    case Action::Finish:
        return ROUTE_FINISH;
    case Action::Message:
        return ROUTE_MESSAGE;
    case Action::FaceMessage:
        return ROUTE_FACE_MESSAGE;
    case Action::FadeOut:
        return ROUTE_FADE_OUT;
    case Action::FadeIn:
        return ROUTE_FADE_IN;
    case Action::Walk:
        return ROUTE_WALK;
    case Action::Turn:
        return ROUTE_TURN;
    }
    return ROUTE_TURN;
}

u32 script_walk_motion(u32 ticks, u32 repeats) {
    using Motion = bof3::ScriptWalk::Motion;
    switch (session_field_controls().script_walk.motion(ticks, repeats)) {
    case Motion::Read:
        return ROUTE_READ;
    case Motion::Continue:
        return ROUTE_CONTINUE;
    case Motion::Repeat:
        return ROUTE_REPEAT;
    }
    return ROUTE_READ;
}

WalkEntrance session_walk_entrance(i32 large, i32 dx, i32 dy) {
    const auto& arrival = session_field_controls().arrival;
    const auto strides = large ? arrival.large_entry : arrival.entry;
    return {project_coordinate(dx / kScale * strides * 16, 0), project_coordinate(dy / kScale * strides * 16, 0),
            strides + 1};
}

WalkBoundary session_walk_boundary(i32 leaving, u32 counter) {
    const auto& arrival = session_field_controls().arrival;
    const auto next = arrival.boundary(leaving != 0, counter, arrival.exit);
    return {next.counter, next.change, next.arrived};
}

namespace {
using CellWalk = bof3::CellWalk;
constexpr CellWalk::Terrain cell_terrain{
    [](CellWalk::Facing facing) { return cell_open(static_cast<u32>(facing)) != 0; },
    [](CellWalk::Facing facing) {
        const auto point = cell_neighbor(static_cast<u32>(facing));
        return CellWalk::Point{point.x / kScale, point.y / kScale};
    },
    [](CellWalk::Point p, CellWalk::Facing facing) {
        const auto sample =
            cell_height(project_coordinate(p.x, 0), project_coordinate(p.y, 0), static_cast<u32>(facing));
        return CellWalk::Step{sample.rise, sample.active != 0};
    },
    [](CellWalk::Point p) { return cell_floor(project_coordinate(p.x, 0), project_coordinate(p.y, 0)); }};
} // namespace

u32 session_cell_facing(u32 facing, i32 height) {
    const auto& field = session_field_controls();
    return static_cast<u32>(
        field.cell_walk.choose(static_cast<CellWalk::Facing>(facing), height, field.walk.rules.max_step, cell_terrain));
}

i32 session_cell_ledge(u32 facing, i32 x, i32 y, i32 wide) {
    const auto& field = session_field_controls();
    return field.cell_walk.ledge(static_cast<CellWalk::Facing>(facing), {x / kScale, y / kScale}, wide != 0,
                                 field.walk.rules.max_step, cell_terrain);
}

CellFall session_cell_spin(u32 facing, i32 height, i32 speed) {
    const auto& cell = session_field_controls().cell_walk;
    const auto fall = cell.spin(static_cast<CellWalk::Facing>(facing), height, speed, cell.gravity);
    return {static_cast<u32>(fall.facing), static_cast<i16>(fall.height), static_cast<i32>(fall.speed)};
}

i32 session_cell_exit(i32 floor, i32 height) {
    return session_field_controls().cell_walk.below_exit(floor, height);
}

FieldStride session_route_wait(u32 remaining) {
    const auto timer = session_field_controls().route_wait.advance(remaining);
    return {timer.remaining, timer.resume, 0};
}

i32 session_route_alternative(u32 facing, const u8* preferred, u32 count, u32 attempt) {
    using Facing = bof3::RouteWait::Facing;
    const auto result =
        session_field_controls().route_wait.alternative(static_cast<Facing>(facing), {preferred, count}, attempt);
    return result < Facing::None ? static_cast<i32>(result) : -1;
}

u32 session_route_rotate(u32 facing) {
    using Facing = bof3::RouteWait::Facing;
    const auto result = session_field_controls().route_wait.rotate(static_cast<Facing>(facing));
    return result < Facing::None ? static_cast<u32>(result) : facing;
}

i32 session_route_respond(i32 clear, i32 walking, i32 waiting, i32 scripted) {
    using Step = bof3::RouteWait::Step;
    switch (session_field_controls().route_wait.respond({clear != 0, walking != 0, waiting != 0, scripted != 0})) {
    case Step::Resume:
        return ROUTE_RESUME;
    case Step::Restore:
        return ROUTE_RESTORE;
    case Step::Move:
        return ROUTE_MOVE;
    case Step::Blocked:
        return ROUTE_BLOCKED;
    }
    return ROUTE_BLOCKED;
}

RouteUpdate session_route_sync(i32 slope, i32 walking, i32 moving, i32 locked, i32 unset, i32 matches) {
    using Motion = bof3::RouteWait::Motion;
    const auto change = session_field_controls().route_wait.synchronize(
        {slope != 0, walking != 0, moving != 0, locked != 0, unset != 0, matches != 0});
    return {change.action == Motion::Slope, change.action != Motion::Keep, change.action == Motion::Update,
            change.moving, change.reset};
}
