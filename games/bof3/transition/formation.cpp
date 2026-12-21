#include <bof3/battle_members.hpp>
#include <bof3/field_controls.hpp>
#include <bof3/party_gather.hpp>
#include <bof3/types.hpp>

#include "session_field.h"
#include "session_formation.h"

#include <limits>
#include <span>

using bof3::usize;

namespace {
using Layout = bof3::EncounterLayout;
constexpr bof3::f64 cell = 65536;
constexpr auto point(FormationPoint p) noexcept -> Layout::Point {
    return {p.x / cell, p.y / cell};
}
bool project(Layout::Point p, FormationPoint& out) noexcept {
    const auto fits = [](bof3::f64 n) {
        return n >= std::numeric_limits<bof3::i32>::min() / cell && n <= std::numeric_limits<bof3::i32>::max() / cell;
    };
    if (!fits(p.x) || !fits(p.y)) return false;
    out = {static_cast<bof3::i32>(p.x * cell), static_cast<bof3::i32>(p.y * cell)};
    return true;
}

bool clear(bool enemy, bof3::u32 slot, bof3::u32 end, FormationPoint at, bof3::u32 reach) {
    return Layout::clear(
        slot, end, [=](bof3::u32 i) { return formation_occupied(enemy, i); },
        [=](bof3::u32 i) { return formation_separated(enemy, at, reach, i); });
}
} // namespace

bof3::u32 session_formation_pick(bof3::u32 draw, const bof3::u8* rows, bof3::u32 stride, bof3::u32 offset) {
    const auto layout = session_field_controls().encounters.layout;
    bool valid = true;
    const auto count = [&valid] {
        const bof3::u32 n = formation_row_count();
        valid = n <= std::numeric_limits<bof3::u8>::max();
        return valid ? n : 0u;
    };
    const auto selected = layout.pick(
        draw, [=](bof3::u32 i) { return rows[usize{i} * stride + offset]; }, count,
        [](bof3::u32 sum) { return static_cast<bof3::u8>(sum); });
    return valid ? selected : std::numeric_limits<bof3::u32>::max();
}

bof3::i32 session_formation_spawn(bof3::u32 chance, bof3::u32 draw) {
    return session_field_controls().encounters.layout.spawn(chance, draw);
}

bof3::i32 session_formation_order(bof3::u8* order, bof3::u32 count) {
    return Layout::prioritize(std::span{order, count}, formation_large);
}

bof3::i32 session_formation_party(bof3::u32 slot, FormationPoint origin, FormationPoint offset, bof3::u32 facing,
                                  bof3::u32 flip, bof3::u32 capacity) {
    const auto layout = session_field_controls().encounters.layout;
    Layout::Point last{};
    const auto reach = static_cast<bof3::u32>(formation_large(slot));
    const auto placed = layout.party(last, point(origin), point(offset), facing, flip != 0, [=](Layout::Point pos) {
        FormationPoint at{};
        if (!project(pos, at)) return false;
        formation_party_write(slot, at);
        return clear(false, slot, capacity, at, reach) && formation_party_probe(slot, at);
    });
    // The failed search leaves the next (untested) position in scratch.
    FormationPoint at{};
    if (!placed && project(last, at)) formation_party_write(slot, at);
    return placed;
}

bof3::i32 session_formation_enemy(bof3::u32 slot, FormationPoint origin, FormationPoint offset, bof3::u32 facing,
                                  bof3::u32 probes, bof3::u32 reach) {
    const auto layout = session_field_controls().encounters.layout;
    return layout.enemy(
        point(origin), point(offset), facing, probes,
        [](bof3::u32 i) {
            const auto delta = formation_spiral(i);
            return Layout::Point{static_cast<bof3::f64>(delta.x), static_cast<bof3::f64>(delta.y)};
        },
        [=](Layout::Point pos) {
            FormationPoint at{};
            return project(pos, at) && formation_enemy_probe(slot, at, reach) && clear(true, slot, slot, at, reach);
        });
}

void session_battle_lineup(bof3::u32 encounter, FormationPoint origin) {
    (void)session_battle_members().begin(encounter, point(origin));
}

bof3::i32 session_battle_position(bof3::u32 character, bof3::u32 slot, FormationPoint offset, bof3::u32 direction,
                                  FormationPoint* output) {
    const auto members = session_battle_members();
    Layout::Point position{};
    if (!members.position(point(offset), direction, &position)) return 0;
    if (!project(position, *output)) return 0;
    return members.append(character, slot, position) ? 1 : 0;
}

GatherState session_gather_state() {
    const auto& gather = session_party_gather();
    FormationPoint origin{};
    if (!project(gather.origin, origin)) return {};
    return {gather.active, static_cast<bof3::u32>(gather.mode), gather.slot, origin};
}

void session_gather_begin(bof3::u32 mode, bof3::i32 x, bof3::i32 y) {
    session_party_gather().begin(static_cast<bof3::PartyGather::Mode>(mode), point({x, y}));
}

void session_gather_stop() {
    session_party_gather().stop();
}

void session_gather_cursor(bof3::u32 slot) {
    session_party_gather().slot = slot;
}

GatherPlan session_gather(GatherFrame frame) {
    using Gather = bof3::PartyGather;
    using Action = Gather::Action;
    const auto& gather = session_party_gather();
    const auto slot = gather.slot;
    if (gather.mode > Gather::Mode::Drop || slot >= std::numeric_limits<bof3::u32>::digits) return {};
    const auto plan = gather.advance({frame.count, point(frame.leader), frame.forward != 0,
                                      (frame.skipped & (1U << slot)) != 0, slot && (frame.skipped & (1U << (slot - 1))),
                                      frame.previous_ready != 0, frame.leader_ready != 0});
    bof3::u32 row = 0;
    switch (plan.action) {
    case Action::Followers:
        row = 1;
        break;
    case Action::LadderForward:
        row = 2;
        break;
    case Action::LadderBack:
        row = 3;
        break;
    case Action::Walk:
        row = 4;
        break;
    default:
        break;
    }
    return {plan.next,
            row,
            plan.action == Action::Leader,
            plan.action == Action::Followers,
            plan.action == Action::Drop,
            plan.action == Action::Land,
            plan.complete};
}
