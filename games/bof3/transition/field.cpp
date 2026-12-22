#include <bof3/field_controls.hpp>
#include <bof3/field_motion.hpp>
#include <bof3/types.hpp>

#include "../legacy/src/world_map_layout.hpp"
#include "field_bridge_internal.hpp"
#include "session_contact.h"
#include "session_field.h"
#include "session_world.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>

using bof3::i32;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using bof3::usize;
using bof3::transition::field_bridge::observe_actor;
using bof3::transition::field_bridge::observe_motion;
using bof3::transition::field_bridge::project_coordinate;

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
    if (std::abs(x0 - x1) + std::abs(y0 - y1) > std::numeric_limits<bof3::i8>::max()) return 0;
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
