#include <bof3/field_controls.hpp>
#include <bof3/field_motion.hpp>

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
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <limits>

unsigned session_field_directions(unsigned keys, int confused) {
    return session_field_controls().directions(keys, confused != 0);
}

int session_field_facing(unsigned keys) {
    const auto direction = session_field_controls().face(keys);
    return direction == bof3::FieldControls::Facing::None ? -1 : static_cast<int>(direction);
}

unsigned session_turn_ticks(void) {
    return session_field_controls().turn_ticks;
}

int session_field_pace(int poisoned, int locked, int walk_only, int held, unsigned auto_run) {
    using Pace = bof3::FieldControls::Pace;
    const auto pace = session_field_controls().pace({poisoned != 0, locked != 0, walk_only != 0, held != 0, auto_run});
    return pace == Pace::Keep ? -1 : static_cast<int>(pace == Pace::Run);
}

FieldStride session_field_stride(unsigned ticks, int running) {
    const auto step = session_field_controls().stride(ticks, running != 0);
    return {step.remaining, step.end, step.animate};
}

namespace {
// A binary64 value represents every imported coordinate and a full step exactly.
// Wrap only at the projection boundary, retaining the fractional height bits.
constexpr double scale = 65536.0;

int project_coordinate(double value, int fallback) {
    if (!std::isfinite(value)) return fallback;
    constexpr double half = scale / 2;
    if (value >= -half && value < half) return static_cast<int>(value * scale);
    double wrapped = std::fmod(value, scale);
    if (wrapped >= half) wrapped -= scale;
    if (wrapped < -half) wrapped += scale;
    return static_cast<int>(wrapped * scale);
}

bof3::FieldMotion observe_motion(const FieldMotionFrame& frame) {
    return {frame.dx / scale, frame.dy / scale, static_cast<double>(frame.dz), frame.remaining, true};
}

bof3::FieldActor observe_actor(const FieldPhase& phase, unsigned character, bool follower) {
    return {character,       phase.mode,      phase.step,      follower,
            phase.x / scale, phase.y / scale, phase.z / scale, phase.facing};
}
} // namespace

FieldStride session_field_motion(unsigned slot, unsigned character, int first, int running, FieldMotionFrame* frame) {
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
    constexpr unsigned max_byte = std::numeric_limits<std::uint8_t>::max();
    frame->remaining = std::min(step.remaining, max_byte);
    if (actor.facing <= max_byte) frame->facing = actor.facing;
    walker.published =
        observe_actor({phase.mode, phase.step, frame->facing, frame->x, frame->y, frame->z}, character, last.follower);
    walker.last_route = observe_motion(*frame);
    return {frame->remaining, step.end, step.animate};
}

int session_field_path(int x0, int y0, int x1, int y1, unsigned (*clearance)(int, int), int single) {
    const auto& field = session_field_controls();
    if (single) return field.path.step({x0, y0}, {x1, y1}, clearance);
    // Only the original overlay uses a signed byte for the remaining distance.
    // A longer route can never complete in that budget, even with both axes advancing.
    if (std::abs(x0 - x1) + std::abs(y0 - y1) > std::numeric_limits<std::int8_t>::max()) return 0;
    return field.path.walk({x0, y0}, {x1, y1}, clearance);
}

unsigned session_map_region(const unsigned* areas, unsigned count, unsigned current) {
    const auto index = session_field_controls().map.region({areas, count}, current);
    return index < count ? static_cast<unsigned>(index) : count;
}

MapLandmark session_map_landmark(unsigned region, const unsigned char* records, int x, int y) {
    using namespace bof3::legacy;
    const auto* layout = std::ranges::find(regions, region, &RegionLayout::area);
    if (!records || layout == std::end(regions)) return {};
    // The pinned overlays pack four-byte fishing entries immediately before unrelated portal data.
    constexpr auto capacity = std::ranges::max(regions, {}, &RegionLayout::fishing).fishing;
    std::array<bof3::WorldMapControls::Landmark, capacity> points{};
    for (std::size_t i = 0; i < layout->fishing; ++i) {
        const auto* record = records + 4 * i;
        points[i] = {record[0], record[1], record[2], record[3]};
    }
    const auto hit = session_field_controls().map.landmark(std::span{points}.first(layout->fishing), x, y);
    if (!hit || hit->area > std::numeric_limits<std::uint16_t>::max() ||
        hit->selector > std::numeric_limits<std::uint8_t>::max())
        return {};
    return {hit->area, hit->selector, 1};
}

unsigned session_map_action(int enabled, int enter, int banner, int camp, int guide, int cell, int crossing) {
    using Action = bof3::WorldMapControls::Action;
    static_assert(
        static_cast<unsigned>(Action::None) == MAP_NONE && static_cast<unsigned>(Action::Enter) == MAP_ENTER &&
        static_cast<unsigned>(Action::Spot) == MAP_SPOT && static_cast<unsigned>(Action::Banner) == MAP_BANNER &&
        static_cast<unsigned>(Action::Camp) == MAP_CAMP && static_cast<unsigned>(Action::Guide) == MAP_GUIDE);
    const auto code = static_cast<unsigned char>(cell);
    return static_cast<unsigned>(
        session_field_controls().map.choose({enabled != 0, enter != 0, banner != 0, camp != 0, guide != 0, code == 0xae,
                                             (code & 0xf0) == 0xa0, crossing != 0, code == 0xa0 || code == 0xa1}));
}

unsigned session_map_banner(unsigned current) {
    return session_field_controls().map.next_banner(current);
}

unsigned session_camp_route(int locked, int unavailable_form, int desert, int event) {
    using Camp = bof3::WorldMapControls::Camp;
    static_assert(static_cast<unsigned>(Camp::Blocked) == CAMP_BLOCKED &&
                  static_cast<unsigned>(Camp::Region) == CAMP_REGION &&
                  static_cast<unsigned>(Camp::Desert) == CAMP_DESERT &&
                  static_cast<unsigned>(Camp::DesertEvent) == CAMP_DESERT_EVENT);
    return static_cast<unsigned>(
        session_field_controls().map.camp({locked != 0, unavailable_form != 0, desert != 0, event != 0}));
}

using Contact = bof3::FieldContact;
using Role = Contact::Role;
static_assert(static_cast<unsigned>(Role::Other) == CONTACT_OTHER &&
              static_cast<unsigned>(Role::Garr) == CONTACT_GARR && static_cast<unsigned>(Role::Rei) == CONTACT_REI &&
              static_cast<unsigned>(Role::Teepo) == CONTACT_TEEPO &&
              static_cast<unsigned>(Role::Peco) == CONTACT_PECO &&
              static_cast<unsigned>(Role::Pajamas) == CONTACT_PAJAMAS &&
              static_cast<unsigned>(Role::Whelp) == CONTACT_WHELP);

int session_personal(unsigned role, int pressed, int on_map) {
    return session_field_controls().contact.personal(static_cast<Role>(role), pressed != 0, on_map != 0);
}

int session_kick(unsigned role, int straight, int running) {
    return session_field_controls().contact.kick(static_cast<Role>(role), straight != 0, running != 0);
}

unsigned session_push(unsigned role, int straight, unsigned elapsed) {
    using Push = Contact::Push;
    static_assert(static_cast<unsigned>(Push::None) == PUSH_NONE && static_cast<unsigned>(Push::Hold) == PUSH_HOLD &&
                  static_cast<unsigned>(Push::Start) == PUSH_START);
    const auto& policy = session_field_controls().contact;
    return static_cast<unsigned>(policy.push(static_cast<Role>(role), straight != 0, elapsed, policy.push_ticks));
}

unsigned session_talk(int scripted, int silent, int on_map, int alternate) {
    using Talk = Contact::Talk;
    static_assert(
        static_cast<unsigned>(Talk::Ignore) == TALK_IGNORE && static_cast<unsigned>(Talk::Route) == TALK_ROUTE &&
        static_cast<unsigned>(Talk::Silent) == TALK_SILENT && static_cast<unsigned>(Talk::Direct) == TALK_DIRECT &&
        static_cast<unsigned>(Talk::Alternate) == TALK_ALTERNATE);
    return static_cast<unsigned>(
        session_field_controls().contact.talk(scripted != 0, silent != 0, on_map != 0, alternate != 0));
}

int session_interact(int cooling, int pressed, unsigned facing, int (*actor)(unsigned, int), int (*event)(void),
                     int (*inspect)(unsigned)) {
    return session_field_controls().contact.interact(cooling != 0, pressed != 0, {facing, actor, event, inspect});
}

using Arrival = bof3::WalkArrival;

ArrivalLanding session_arrival_land(int follower, int on_map, int running, unsigned streak) {
    const auto& policy = session_field_controls().arrival;
    const auto member = follower ? Arrival::Member::Follower : Arrival::Member::Leader;
    const auto start = policy.land({member, on_map != 0, running != 0, streak}, policy.run_threshold);
    return {start.streak, start.regenerate, start.poison};
}

unsigned session_arrival_route(int on_map, ArrivalProbes probes) {
    using Route = Arrival::Route;
    static_assert(
        static_cast<unsigned>(Route::Stay) == ARRIVE_STAY && static_cast<unsigned>(Route::Gate) == ARRIVE_GATE &&
        static_cast<unsigned>(Route::Script) == ARRIVE_SCRIPT &&
        static_cast<unsigned>(Route::Border) == ARRIVE_BORDER && static_cast<unsigned>(Route::Link) == ARRIVE_LINK &&
        static_cast<unsigned>(Route::Return) == ARRIVE_RETURN && static_cast<unsigned>(Route::Forced) == ARRIVE_FORCED);
    // Probes may suspend or hand control to a script. Copy the callable before the first probe.
    const auto route = session_field_controls().arrival.route;
    return static_cast<unsigned>(route(on_map != 0, {probes.gate, probes.scripted, probes.stage_link, probes.border,
                                                     probes.linked, probes.inside, probes.forced}));
}

unsigned session_arrival_distance(unsigned facing) {
    return session_field_controls().arrival.distance(static_cast<bof3::WalkStep::Facing>(facing));
}

int session_arrival_encounter(int on_map, int forced, int pending) {
    return session_field_controls().arrival.encounter({on_map != 0, forced != 0, pending != 0});
}

int session_arrival_continue(int scripted, int pending, int held) {
    return session_field_controls().arrival.continue_walk(scripted != 0, pending != 0, held != 0);
}

int session_arrival_rest(int moving, int walking) {
    return session_field_controls().arrival.rest(moving != 0, walking != 0);
}

FieldPhase session_field_resume(unsigned slot, unsigned character, int follower, FieldPhase phase) {
    const auto task = session_walkers().task(slot);
    const auto incoming = observe_actor(phase, character, follower != 0);
    const auto state = task.resume(incoming);
    // Values wider than an imported selector or non-finite pose coordinates
    // cannot project cleanly back into the legacy actor record.
    constexpr auto limit = std::numeric_limits<std::uint8_t>::max();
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

int session_field_begin(int script, int pending, int leaving, FieldRequests actions) {
    using Routine = bof3::FieldRoutine;
    static_assert(static_cast<unsigned>(Routine::HeavyFloor) == FIELD_HEAVY &&
                  static_cast<unsigned>(Routine::Scene) == FIELD_SCENE);
    const auto begin = session_field_controls().routine.begin_walk;
    return begin({script != 0, pending != 0, leaving != 0},
                 {actions.request, actions.held, actions.confused, actions.reset});
}

unsigned session_field_entry(int hidden, int desert) {
    using Entry = bof3::FieldRoutine::Entry;
    static_assert(static_cast<unsigned>(Entry::Travel) == FIELD_ENTRY_TRAVEL &&
                  static_cast<unsigned>(Entry::Hidden) == FIELD_ENTRY_HIDDEN &&
                  static_cast<unsigned>(Entry::Desert) == FIELD_ENTRY_DESERT);
    return static_cast<unsigned>(session_field_controls().routine.enter(hidden != 0, desert != 0));
}

using Dispatch = bof3::PartyWalk;
using Intent = Dispatch::Intent;
using Move = Dispatch::Action;
static_assert(static_cast<unsigned>(Intent::Wait) == WALK_WAIT &&
              static_cast<unsigned>(Intent::TryStep) == WALK_TRY_STEP &&
              static_cast<unsigned>(Intent::Turn) == WALK_TURN &&
              static_cast<unsigned>(Intent::Release) == WALK_RELEASE &&
              static_cast<unsigned>(Intent::Camera) == WALK_CAMERA &&
              static_cast<unsigned>(Intent::Gather) == WALK_GATHER &&
              static_cast<unsigned>(Intent::Observe) == WALK_OBSERVE);
static_assert(static_cast<unsigned>(Move::Walk) == WALK_ADVANCE &&
              static_cast<unsigned>(Move::Blocked) == WALK_BLOCKED &&
              static_cast<unsigned>(Move::Ladder) == WALK_LADDER &&
              static_cast<unsigned>(Move::Passage) == WALK_PASSAGE && static_cast<unsigned>(Move::Exit) == WALK_EXIT &&
              static_cast<unsigned>(Move::Jump) == WALK_JUMP && static_cast<unsigned>(Move::Climb) == WALK_CLIMB &&
              static_cast<unsigned>(Move::Interrupted) == WALK_INTERRUPTED);

unsigned party_walk_leader(int locked, int (*request)(unsigned), int (*turning)(), int (*input)()) {
    const auto choose = session_field_controls().party_walk.leader;
    return static_cast<unsigned>(choose(locked != 0, {request, turning, input}));
}

unsigned party_walk_follower(int camera, int gathering, int busy, int (*request)(unsigned), int (*personal)(),
                             int (*idle)()) {
    const auto choose = session_field_controls().party_walk.follower;
    return static_cast<unsigned>(choose({camera != 0, gathering != 0, busy != 0}, {request, personal, idle}));
}

unsigned party_walk_move(int follower, unsigned action) {
    // The source uses its empty byte for a scripted interruption. Unknown
    // terrain outcomes leave this tick untouched, like an already staged exit.
    if (action == std::numeric_limits<std::uint8_t>::max())
        action = WALK_INTERRUPTED;
    else if (action > WALK_CLIMB)
        return WALK_EXIT;
    return static_cast<unsigned>(session_field_controls().party_walk.move(follower != 0, static_cast<Move>(action)));
}

int party_walk_ascending(unsigned facing) {
    return session_field_controls().party_walk.ascending(static_cast<bof3::WalkStep::Facing>(facing));
}

int party_walk_clear_marker(int remaining, int (*occupied)()) {
    const auto clear = session_field_controls().party_walk.clear_marker;
    return clear(remaining, occupied);
}

int party_walk_marker_steps() {
    return static_cast<int>(
        std::min<unsigned>(session_field_controls().party_walk.marker_steps, std::numeric_limits<int>::max()));
}

void session_jump(unsigned phase, unsigned remaining) {
    using Jump = bof3::PartyJump;
    if (phase > static_cast<unsigned>(Jump::Phase::Land)) return;
    const auto jump = session_field_controls().jump;
    const Jump::Effects effects{jump_begin,
                                jump_animation,
                                [] {
                                    const auto input = jump_approach();
                                    return Jump::Approach{input.x / scale, input.y / scale, input.rate, input.size};
                                },
                                [](Jump::Flight flight) {
                                    jump_launch(project_coordinate(flight.dx, 0), project_coordinate(flight.dy, 0),
                                                static_cast<int>(flight.rise), static_cast<int>(flight.gravity),
                                                flight.ticks, flight.camera_speed);
                                },
                                [](bool drop, unsigned ticks) { jump_travel(drop, ticks); },
                                jump_advance,
                                [] {
                                    const auto sample = jump_height();
                                    return Jump::Height{sample.position, sample.floor, sample.speed};
                                },
                                [](int floor, bool hard) { jump_land(floor, hard); },
                                [](bool locked) { jump_animate(locked); },
                                jump_walk,
                                jump_release};
    jump.update(jump.rules, static_cast<Jump::Phase>(phase), remaining, effects);
}

int script_walk_align(int coordinate) {
    return project_coordinate(session_field_controls().script_walk.align(coordinate / scale), coordinate);
}

unsigned script_walk_record(unsigned flags, int blocked, int locked, int moving) {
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

unsigned script_walk_motion(unsigned ticks, unsigned repeats) {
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

WalkEntrance session_walk_entrance(int large, int dx, int dy) {
    const auto& arrival = session_field_controls().arrival;
    const auto strides = large ? arrival.large_entry : arrival.entry;
    return {project_coordinate(dx / scale * strides * 16, 0), project_coordinate(dy / scale * strides * 16, 0),
            strides + 1};
}

WalkBoundary session_walk_boundary(int leaving, unsigned counter) {
    const auto& arrival = session_field_controls().arrival;
    const auto next = arrival.boundary(leaving != 0, counter, arrival.exit);
    return {next.counter, next.change, next.arrived};
}

namespace {
using CellWalk = bof3::CellWalk;
constexpr CellWalk::Terrain cell_terrain{
    [](CellWalk::Facing facing) { return cell_open(static_cast<unsigned>(facing)) != 0; },
    [](CellWalk::Facing facing) {
        const auto point = cell_neighbor(static_cast<unsigned>(facing));
        return CellWalk::Point{point.x / scale, point.y / scale};
    },
    [](CellWalk::Point p, CellWalk::Facing facing) {
        const auto sample =
            cell_height(project_coordinate(p.x, 0), project_coordinate(p.y, 0), static_cast<unsigned>(facing));
        return CellWalk::Step{sample.rise, sample.active != 0};
    },
    [](CellWalk::Point p) { return cell_floor(project_coordinate(p.x, 0), project_coordinate(p.y, 0)); }};
} // namespace

unsigned session_cell_facing(unsigned facing, int height) {
    const auto& field = session_field_controls();
    return static_cast<unsigned>(
        field.cell_walk.choose(static_cast<CellWalk::Facing>(facing), height, field.walk.rules.max_step, cell_terrain));
}

int session_cell_ledge(unsigned facing, int x, int y, int wide) {
    const auto& field = session_field_controls();
    return field.cell_walk.ledge(static_cast<CellWalk::Facing>(facing), {x / scale, y / scale}, wide != 0,
                                 field.walk.rules.max_step, cell_terrain);
}

CellFall session_cell_spin(unsigned facing, int height, int speed) {
    const auto& cell = session_field_controls().cell_walk;
    const auto fall = cell.spin(static_cast<CellWalk::Facing>(facing), height, speed, cell.gravity);
    return {static_cast<unsigned>(fall.facing), static_cast<short>(fall.height), static_cast<int>(fall.speed)};
}

int session_cell_exit(int floor, int height) {
    return session_field_controls().cell_walk.below_exit(floor, height);
}

void session_ladder(int down, unsigned phase) {
    using Ladder = bof3::PartyLadder;
    static constexpr Ladder::Effects effects{
        ladder_advance,     ladder_select, ladder_animate,    ladder_change_area, ladder_shift,     ladder_floor,
        ladder_target,      ladder_grip,   ladder_fade,       ladder_place,       ladder_grab,      ladder_rise_begin,
        ladder_clear_entry, ladder_rise,   ladder_exit_begin, ladder_exit,        ladder_begin,     ladder_approach,
        ladder_turn,        ladder_wait,   ladder_lower,      ladder_touch,       ladder_frame_due, ladder_pose,
        ladder_delay,       ladder_release};
    const auto ladder = session_field_controls().ladder;
    if (down) {
        if (phase <= static_cast<unsigned>(Ladder::Down::Dismount))
            ladder.descend(ladder.rules, static_cast<Ladder::Down>(phase), effects);
    } else if (phase <= static_cast<unsigned>(Ladder::Up::Exit))
        ladder.ascend(ladder.rules, static_cast<Ladder::Up>(phase), effects);
}

unsigned session_forage_action(unsigned step, unsigned remaining, unsigned result) {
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

unsigned session_forage_coins(unsigned roll) {
    return session_field_controls().forage.coins(roll);
}

unsigned session_forage_quantity(void) {
    return session_field_controls().forage.quantity;
}

void session_forage_probe(int x, int y, unsigned multiplier, ForageSpawn spawn) {
    bof3::FieldForage::sweep(x / scale, y / scale, [=](double column, double row) {
        return party_forage_cell(static_cast<short>(static_cast<int>(column)),
                                 static_cast<short>(static_cast<int>(row)), multiplier, spawn) != 0;
    });
}

void session_party_frame(void) {
    using Modes = bof3::PartyModes;
    static constexpr Modes::FrameEffects effects{
        party_frame_gather, party_frame_size,     [](unsigned slot) { return party_frame_locked(slot) != 0; },
        party_frame_leader, party_frame_follower,
    };
    const auto frame = session_field_controls().party_modes.frame;
    frame(effects);
}

void session_leader_switch(unsigned step) {
    using Modes = bof3::PartyModes;
    if (step > static_cast<unsigned>(Modes::SwitchStep::End)) return;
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
        [](double x, double y) { return switch_read_height(project_coordinate(x, 0), project_coordinate(y, 0)); },
        [](double x, double y, unsigned width, int height) {
            return switch_probe_spot(project_coordinate(x, 0), project_coordinate(y, 0), width, height) != 0;
        },
        [](double x, double y) { switch_stage_xy(project_coordinate(x, 0), project_coordinate(y, 0)); },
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
        [](unsigned slot, double x, double y) {
            switch_set_member_xy(slot, project_coordinate(x, 0), project_coordinate(y, 0));
        },
        switch_set_member_height,
        switch_select_script,
        [] {
            const auto cam = switch_camera();
            return Modes::Camera{cam.x / scale, cam.y / scale, cam.height};
        },
        [](unsigned speed, double target_x, double target_y, int rise, unsigned steps) {
            // Retail stores the scroll divisor in a single unsigned byte and the rise in s16.
            const auto& policy = session_field_controls().party_modes;
            const int delta = policy.camera_height_delta(static_cast<std::int16_t>(rise), steps & 0xffu);
            switch_apply_camera(speed, project_coordinate(target_x, 0), project_coordinate(target_y, 0), delta);
        },
        switch_set_leader_timer,
        [] { return switch_camera_moving() != 0; },
        switch_finish,
    };
    modes.leader_switch(modes, static_cast<Modes::SwitchStep>(step), effects);
}

void session_menu_run(unsigned step) {
    using Modes = bof3::PartyModes;
    static constexpr Modes::MenuEffects effects{
        menu_request,
        [] { return menu_open() != 0; },
        menu_close,
    };
    const auto menu = session_field_controls().party_modes.menu_run;
    menu(step, effects);
}

void session_battle_gather(unsigned step) {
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
        [](unsigned slot) { return battle_gather_follower_ready(slot) != 0; },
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

int session_follower_resume(int active) {
    return session_field_controls().party_modes.follower_resume(active != 0) ? 1 : 0;
}

FieldStride session_route_wait(unsigned remaining) {
    const auto timer = session_field_controls().route_wait.advance(remaining);
    return {timer.remaining, timer.resume, 0};
}

int session_route_alternative(unsigned facing, const unsigned char* preferred, unsigned count, unsigned attempt) {
    using Facing = bof3::RouteWait::Facing;
    const auto result =
        session_field_controls().route_wait.alternative(static_cast<Facing>(facing), {preferred, count}, attempt);
    return result < Facing::None ? static_cast<int>(result) : -1;
}

unsigned session_route_rotate(unsigned facing) {
    using Facing = bof3::RouteWait::Facing;
    const auto result = session_field_controls().route_wait.rotate(static_cast<Facing>(facing));
    return result < Facing::None ? static_cast<unsigned>(result) : facing;
}

int session_route_respond(int clear, int walking, int waiting, int scripted) {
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

RouteUpdate session_route_sync(int slope, int walking, int moving, int locked, int unset, int matches) {
    using Motion = bof3::RouteWait::Motion;
    const auto change = session_field_controls().route_wait.synchronize(
        {slope != 0, walking != 0, moving != 0, locked != 0, unset != 0, matches != 0});
    return {change.action == Motion::Slope, change.action != Motion::Keep, change.action == Motion::Update,
            change.moving, change.reset};
}
