#include <bof3/field_controls.hpp>
#include <bof3/field_motion.hpp>
#include <bof3/types.hpp>

#include "../legacy/src/world_map_layout.hpp"
#include "session_actor.h"
#include "session_arrival.h"
#include "session_cell_walk.h"
#include "session_contact.h"
#include "session_field.h"
#include "session_forage.h"
#include "session_jump.h"
#include "session_ladder.h"
#include "session_party_modes.h"
#include "session_party_walk.h"
#include "session_script_walk.h"
#include "session_world.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>

using bof3::f64;
using bof3::i16;
using bof3::i32;
using bof3::i8;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using bof3::usize;

u32 session_field_directions(u32 keys, i32 confused) {
    return session_field_controls().directions(keys, confused != 0);
}

i32 session_field_facing(u32 keys) {
    const auto direction = session_field_controls().face(keys);
    return direction == bof3::FieldControls::Facing::None ? -1 : static_cast<i32>(direction);
}

u32 session_turn_ticks(void) {
    return session_field_controls().turn_ticks;
}

i32 session_field_pace(i32 poisoned, i32 locked, i32 walk_only, i32 held, u32 auto_run) {
    using Pace = bof3::FieldControls::Pace;
    const auto pace = session_field_controls().pace({poisoned != 0, locked != 0, walk_only != 0, held != 0, auto_run});
    return pace == Pace::Keep ? -1 : static_cast<i32>(pace == Pace::Run);
}

FieldStride session_field_stride(u32 ticks, i32 running) {
    const auto step = session_field_controls().stride(ticks, running != 0);
    return {step.remaining, step.end, step.animate};
}

namespace {
// A binary64 value represents every imported coordinate and a full step exactly.
// Wrap only at the projection boundary, retaining the fractional height bits.
constexpr f64 scale = 65536.0;

i32 project_coordinate(f64 value, i32 fallback) {
    if (!std::isfinite(value)) return fallback;
    constexpr f64 half = scale / 2;
    if (value >= -half && value < half) return static_cast<i32>(value * scale);
    f64 wrapped = std::fmod(value, scale);
    if (wrapped >= half) wrapped -= scale;
    if (wrapped < -half) wrapped += scale;
    return static_cast<i32>(wrapped * scale);
}

bof3::FieldMotion observe_motion(const FieldMotionFrame& frame) {
    return {frame.dx / scale, frame.dy / scale, static_cast<f64>(frame.dz), frame.remaining, true};
}

bof3::FieldActor observe_actor(const FieldPhase& phase, u32 character, bool follower) {
    return {character,       phase.mode,      phase.step,      follower,
            phase.x / scale, phase.y / scale, phase.z / scale, phase.facing};
}
} // namespace

FieldStride session_field_motion(u32 slot, u32 character, i32 first, i32 running, FieldMotionFrame* frame) {
    const auto walker = session_walkers().motion(slot);
    auto& actor = walker.current;
    auto& route = walker.route;
    const auto& last = walker.published;
    // A movement callback observes the pose but does not publish task transitions.
    const FieldPhase phase{last.mode, last.step, frame->facing, frame->x, frame->y, frame->z};
    (void)walker.resume(observe_actor(phase, character, last.follower));
    const auto incoming = observe_motion(*frame);
    if (first || !route.active || walker.last_route != incoming) route = incoming;
    const auto step = route.advance(actor, session_field_controls(), first != 0, running != 0);
    frame->x = project_coordinate(actor.x, frame->x);
    frame->y = project_coordinate(actor.y, frame->y);
    frame->z = project_coordinate(actor.height, frame->z);
    constexpr u32 max_byte = std::numeric_limits<u8>::max();
    frame->remaining = std::min(step.remaining, max_byte);
    if (actor.facing <= max_byte) frame->facing = actor.facing;
    walker.published =
        observe_actor({phase.mode, phase.step, frame->facing, frame->x, frame->y, frame->z}, character, last.follower);
    walker.last_route = observe_motion(*frame);
    return {frame->remaining, step.end, step.animate};
}

i32 session_field_path(i32 x0, i32 y0, i32 x1, i32 y1, u32 (*clearance)(i32, i32), i32 single) {
    const auto& field = session_field_controls();
    if (single) return field.path.step({x0, y0}, {x1, y1}, clearance);
    // Only the original overlay uses a signed byte for the remaining distance.
    // A longer route can never complete in that budget, even with both axes advancing.
    if (std::abs(x0 - x1) + std::abs(y0 - y1) > std::numeric_limits<i8>::max()) return 0;
    return field.path.walk({x0, y0}, {x1, y1}, clearance);
}

u32 session_map_region(const u32* areas, u32 count, u32 current) {
    const auto index = session_field_controls().map.region({areas, count}, current);
    return index < count ? static_cast<u32>(index) : count;
}

MapLandmark session_map_landmark(u32 region, const u8* records, i32 x, i32 y) {
    using namespace bof3::legacy;
    const auto* layout = std::ranges::find(regions, region, &RegionLayout::area);
    if (!records || layout == std::end(regions)) return {};
    // The pinned overlays pack four-byte fishing entries immediately before unrelated portal data.
    constexpr auto capacity = std::ranges::max(regions, {}, &RegionLayout::fishing).fishing;
    std::array<bof3::WorldMapControls::Landmark, capacity> points{};
    for (usize i = 0; i < layout->fishing; ++i) {
        const auto* record = records + 4 * i;
        points[i] = {record[0], record[1], record[2], record[3]};
    }
    const auto hit = session_field_controls().map.landmark(std::span{points}.first(layout->fishing), x, y);
    if (!hit || hit->area > std::numeric_limits<u16>::max() || hit->selector > std::numeric_limits<u8>::max())
        return {};
    return {hit->area, hit->selector, 1};
}

u32 session_map_action(i32 enabled, i32 enter, i32 banner, i32 camp, i32 guide, i32 cell, i32 crossing) {
    using Action = bof3::WorldMapControls::Action;
    static_assert(static_cast<u32>(Action::None) == MAP_NONE && static_cast<u32>(Action::Enter) == MAP_ENTER &&
                  static_cast<u32>(Action::Spot) == MAP_SPOT && static_cast<u32>(Action::Banner) == MAP_BANNER &&
                  static_cast<u32>(Action::Camp) == MAP_CAMP && static_cast<u32>(Action::Guide) == MAP_GUIDE);
    const auto code = static_cast<u8>(cell);
    return static_cast<u32>(
        session_field_controls().map.choose({enabled != 0, enter != 0, banner != 0, camp != 0, guide != 0, code == 0xae,
                                             (code & 0xf0) == 0xa0, crossing != 0, code == 0xa0 || code == 0xa1}));
}

u32 session_map_banner(u32 current) {
    return session_field_controls().map.next_banner(current);
}

u32 session_camp_route(i32 locked, i32 unavailable_form, i32 desert, i32 event) {
    using Camp = bof3::WorldMapControls::Camp;
    static_assert(static_cast<u32>(Camp::Blocked) == CAMP_BLOCKED && static_cast<u32>(Camp::Region) == CAMP_REGION &&
                  static_cast<u32>(Camp::Desert) == CAMP_DESERT &&
                  static_cast<u32>(Camp::DesertEvent) == CAMP_DESERT_EVENT);
    return static_cast<u32>(
        session_field_controls().map.camp({locked != 0, unavailable_form != 0, desert != 0, event != 0}));
}

using Contact = bof3::FieldContact;
using Role = Contact::Role;
static_assert(static_cast<u32>(Role::Other) == CONTACT_OTHER && static_cast<u32>(Role::Garr) == CONTACT_GARR &&
              static_cast<u32>(Role::Rei) == CONTACT_REI && static_cast<u32>(Role::Teepo) == CONTACT_TEEPO &&
              static_cast<u32>(Role::Peco) == CONTACT_PECO && static_cast<u32>(Role::Pajamas) == CONTACT_PAJAMAS &&
              static_cast<u32>(Role::Whelp) == CONTACT_WHELP);

i32 session_personal(u32 role, i32 pressed, i32 on_map) {
    return session_field_controls().contact.personal(static_cast<Role>(role), pressed != 0, on_map != 0);
}

i32 session_kick(u32 role, i32 straight, i32 running) {
    return session_field_controls().contact.kick(static_cast<Role>(role), straight != 0, running != 0);
}

u32 session_push(u32 role, i32 straight, u32 elapsed) {
    using Push = Contact::Push;
    static_assert(static_cast<u32>(Push::None) == PUSH_NONE && static_cast<u32>(Push::Hold) == PUSH_HOLD &&
                  static_cast<u32>(Push::Start) == PUSH_START);
    const auto& policy = session_field_controls().contact;
    return static_cast<u32>(policy.push(static_cast<Role>(role), straight != 0, elapsed, policy.push_ticks));
}

u32 session_talk(i32 scripted, i32 silent, i32 on_map, i32 alternate) {
    using Talk = Contact::Talk;
    static_assert(static_cast<u32>(Talk::Ignore) == TALK_IGNORE && static_cast<u32>(Talk::Route) == TALK_ROUTE &&
                  static_cast<u32>(Talk::Silent) == TALK_SILENT && static_cast<u32>(Talk::Direct) == TALK_DIRECT &&
                  static_cast<u32>(Talk::Alternate) == TALK_ALTERNATE);
    return static_cast<u32>(
        session_field_controls().contact.talk(scripted != 0, silent != 0, on_map != 0, alternate != 0));
}

i32 session_interact(i32 cooling, i32 pressed, u32 facing, i32 (*actor)(u32, i32), i32 (*event)(void),
                     i32 (*inspect)(u32)) {
    return session_field_controls().contact.interact(cooling != 0, pressed != 0, {facing, actor, event, inspect});
}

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

FieldPhase session_field_resume(u32 slot, u32 character, i32 follower, FieldPhase phase) {
    const auto task = session_walkers().task(slot);
    const auto incoming = observe_actor(phase, character, follower != 0);
    const auto state = task.resume(incoming);
    // Values wider than an imported selector or non-finite pose coordinates
    // cannot project cleanly back into the legacy actor record.
    constexpr auto limit = std::numeric_limits<u8>::max();
    if (state.mode > limit || state.step > limit || state.facing > limit || !std::isfinite(state.x) ||
        !std::isfinite(state.y) || !std::isfinite(state.height)) {
        task.current = task.published = incoming;
        return phase;
    }
    const FieldPhase projected{state.mode,
                               state.step,
                               state.facing,
                               project_coordinate(state.x, phase.x),
                               project_coordinate(state.y, phase.y),
                               project_coordinate(state.height, phase.z)};
    task.published = observe_actor(projected, character, follower != 0);
    return projected;
}

i32 session_field_begin(i32 script, i32 pending, i32 leaving, FieldRequests actions) {
    using Routine = bof3::FieldRoutine;
    static_assert(static_cast<u32>(Routine::HeavyFloor) == FIELD_HEAVY &&
                  static_cast<u32>(Routine::Scene) == FIELD_SCENE);
    const auto begin = session_field_controls().routine.begin_walk;
    return begin({script != 0, pending != 0, leaving != 0},
                 {actions.request, actions.held, actions.confused, actions.reset});
}

u32 session_field_entry(i32 hidden, i32 desert) {
    using Entry = bof3::FieldRoutine::Entry;
    static_assert(static_cast<u32>(Entry::Travel) == FIELD_ENTRY_TRAVEL &&
                  static_cast<u32>(Entry::Hidden) == FIELD_ENTRY_HIDDEN &&
                  static_cast<u32>(Entry::Desert) == FIELD_ENTRY_DESERT);
    return static_cast<u32>(session_field_controls().routine.enter(hidden != 0, desert != 0));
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
                                    return Jump::Approach{input.x / scale, input.y / scale, input.rate, input.size};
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
    return project_coordinate(session_field_controls().script_walk.align(coordinate / scale), coordinate);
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
    return {project_coordinate(dx / scale * strides * 16, 0), project_coordinate(dy / scale * strides * 16, 0),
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
        return CellWalk::Point{point.x / scale, point.y / scale};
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
    return field.cell_walk.ledge(static_cast<CellWalk::Facing>(facing), {x / scale, y / scale}, wide != 0,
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

void session_ladder(i32 down, u32 phase) {
    using Ladder = bof3::PartyLadder;
    static constexpr Ladder::Effects effects{
        ladder_advance,     ladder_select, ladder_animate,    ladder_change_area, ladder_shift,     ladder_floor,
        ladder_target,      ladder_grip,   ladder_fade,       ladder_place,       ladder_grab,      ladder_rise_begin,
        ladder_clear_entry, ladder_rise,   ladder_exit_begin, ladder_exit,        ladder_begin,     ladder_approach,
        ladder_turn,        ladder_wait,   ladder_lower,      ladder_touch,       ladder_frame_due, ladder_pose,
        ladder_delay,       ladder_release};
    const auto ladder = session_field_controls().ladder;
    if (down) {
        if (phase <= static_cast<u32>(Ladder::Down::Dismount))
            ladder.descend(ladder.rules, static_cast<Ladder::Down>(phase), effects);
    } else if (phase <= static_cast<u32>(Ladder::Up::Exit))
        ladder.ascend(ladder.rules, static_cast<Ladder::Up>(phase), effects);
}

u32 session_forage_action(u32 step, u32 remaining, u32 result) {
    using Forage = bof3::FieldForage;
    const auto phase = step == 1 ? Forage::Phase::Swing : Forage::Phase::Recover;
    switch (session_field_controls().forage.advance({phase, remaining, result})) {
    case Forage::Action::WindUp:
        return FORAGE_WIND_UP;
    case Forage::Action::Probe:
        return FORAGE_PROBE;
    case Forage::Action::Finish:
        return FORAGE_FINISH;
    case Forage::Action::Select:
        return FORAGE_SELECT;
    case Forage::Action::AwaitMessage:
        return FORAGE_WAIT;
    }
    return FORAGE_WAIT;
}

u32 session_forage_coins(u32 roll) {
    return session_field_controls().forage.coins(roll);
}

u32 session_forage_quantity(void) {
    return session_field_controls().forage.quantity;
}

void session_forage_probe(i32 x, i32 y, u32 multiplier, ForageSpawn spawn) {
    bof3::FieldForage::sweep(x / scale, y / scale, [=](f64 column, f64 row) {
        return party_forage_cell(static_cast<i16>(static_cast<i32>(column)), static_cast<i16>(static_cast<i32>(row)),
                                 multiplier, spawn) != 0;
    });
}

void session_party_frame(void) {
    using Modes = bof3::PartyModes;
    static constexpr Modes::FrameEffects effects{
        party_frame_gather, party_frame_size,     [](u32 slot) { return party_frame_locked(slot) != 0; },
        party_frame_leader, party_frame_follower,
    };
    const auto frame = session_field_controls().party_modes.frame;
    frame(effects);
}

void session_leader_switch(u32 step) {
    using Modes = bof3::PartyModes;
    if (step > static_cast<u32>(Modes::SwitchStep::End)) return;
    const auto modes = session_field_controls().party_modes;
    const Modes::SwitchEffects effects{
        switch_party_size,
        switch_leader_facing,
        [] { return switch_leader_x() / scale; },
        [] { return switch_leader_y() / scale; },
        switch_leader_height,
        [] { return switch_leader_on_map() != 0; },
        switch_saved_flags,
        switch_select_member,
        [](bool reset_state) { switch_select_leader(reset_state ? 1 : 0); },
        switch_member_mode,
        switch_member_width,
        switch_member_facing,
        switch_member_tint,
        [](f64 x, f64 y) { return switch_read_height(project_coordinate(x, 0), project_coordinate(y, 0)); },
        [](f64 x, f64 y, u32 width, i32 height) {
            return switch_probe_spot(project_coordinate(x, 0), project_coordinate(y, 0), width, height) != 0;
        },
        [](f64 x, f64 y) { switch_stage_xy(project_coordinate(x, 0), project_coordinate(y, 0)); },
        switch_stage_height,
        [] { return switch_staged_x() / scale; },
        [] { return switch_staged_y() / scale; },
        switch_save_and_clear_timer,
        switch_restore_timer,
        switch_mark_switching,
        switch_advance_step,
        switch_set_step,
        switch_spin_leader,
        switch_leader_timer,
        switch_set_member_tint,
        switch_finish_member,
        switch_swap_members,
        switch_load_member,
        switch_set_follower_facing,
        [](u32 slot, f64 x, f64 y) { switch_set_member_xy(slot, project_coordinate(x, 0), project_coordinate(y, 0)); },
        switch_set_member_height,
        switch_select_script,
        [] {
            const auto cam = switch_camera();
            return Modes::Camera{cam.x / scale, cam.y / scale, cam.height};
        },
        [](u32 speed, f64 target_x, f64 target_y, i32 rise, u32 steps) {
            // Retail stores the scroll divisor in a single unsigned byte and the rise in s16.
            const auto& policy = session_field_controls().party_modes;
            const i32 delta = policy.camera_height_delta(static_cast<i16>(rise), steps & 0xffu);
            switch_apply_camera(speed, project_coordinate(target_x, 0), project_coordinate(target_y, 0), delta);
        },
        switch_set_leader_timer,
        [] { return switch_camera_moving() != 0; },
        switch_finish,
    };
    modes.leader_switch(modes, static_cast<Modes::SwitchStep>(step), effects);
}

void session_menu_run(u32 step) {
    using Modes = bof3::PartyModes;
    static constexpr Modes::MenuEffects effects{
        menu_request,
        [] { return menu_open() != 0; },
        menu_close,
    };
    const auto menu = session_field_controls().party_modes.menu_run;
    menu(step, effects);
}

void session_battle_gather(u32 step) {
    using Modes = bof3::PartyModes;
    static constexpr Modes::BattleGatherEffects effects{
        [] { return battle_gather_is_random() != 0; },
        battle_gather_roll_preemptive,
        [](bool waiting) { return battle_gather_party_size(waiting ? 1 : 0); },
        battle_gather_prepare_follower,
        battle_gather_clear_indicator,
        battle_gather_set_wait_step,
        [] { return battle_gather_indicator_pending() != 0; },
        [] { return battle_gather_indicator_done() != 0; },
        [](u32 slot) { return battle_gather_follower_ready(slot) != 0; },
        battle_gather_start_battle,
    };
    const auto gather = session_field_controls().party_modes.battle_gather;
    gather(step, effects);
}

void session_personal_action(const PersonalContext* context) {
    using Modes = bof3::PartyModes;
    if (!context) return;
    const auto modes = session_field_controls().party_modes;
    const Modes::PersonalState state{
        context->follower != 0,    context->cancel_input != 0, context->leader_busy != 0, context->request_active != 0,
        context->walk_locked != 0, context->x / scale,         context->y / scale,        context->target_x / scale,
        context->target_y / scale, context->target_wide != 0,
    };
    const Modes::PersonalEffects effects{
        personal_clear_mode,
        personal_run_handler,
        [] { return personal_mode_cleared() != 0; },
        context->follower ? static_cast<void (*)()>([] { personal_finish(1); })
                          : static_cast<void (*)()>([] { personal_finish(0); }),
    };
    modes.personal_action(modes, state, effects);
}

i32 session_follower_resume(i32 active) {
    return session_field_controls().party_modes.follower_resume(active != 0) ? 1 : 0;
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
