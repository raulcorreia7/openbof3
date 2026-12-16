#include <bof3/battle_party.hpp>
#include <bof3/field_controls.hpp>

#include "session_field.h"
#include "session_formation.h"

#include <limits>
#include <span>

namespace {
using Layout = bof3::EncounterLayout;
constexpr double cell = 65536;
constexpr auto point(FormationPoint p) noexcept -> Layout::Point {
    return {p.x / cell, p.y / cell};
}
bool project(Layout::Point p, FormationPoint& out) noexcept {
    const auto fits = [](double n) {
        return n >= std::numeric_limits<int>::min() / cell && n <= std::numeric_limits<int>::max() / cell;
    };
    if (!fits(p.x) || !fits(p.y)) return false;
    out = {static_cast<int>(p.x * cell), static_cast<int>(p.y * cell)};
    return true;
}

bool clear(bool enemy, unsigned slot, unsigned end, FormationPoint at, unsigned reach) {
    return Layout::clear(
        slot, end, [=](unsigned i) { return formation_occupied(enemy, i); },
        [=](unsigned i) { return formation_separated(enemy, at, reach, i); });
}
} // namespace

unsigned session_formation_pick(unsigned draw, const unsigned char* rows, unsigned stride, unsigned offset) {
    const auto layout = session_field_controls().encounters.layout;
    bool valid = true;
    const auto count = [&valid] {
        const unsigned n = formation_row_count();
        valid = n <= std::numeric_limits<unsigned char>::max();
        return valid ? n : 0u;
    };
    const auto selected = layout.pick(
        draw, [=](unsigned i) { return rows[std::size_t{i} * stride + offset]; }, count,
        [](unsigned sum) { return static_cast<unsigned char>(sum); });
    return valid ? selected : std::numeric_limits<unsigned>::max();
}

int session_formation_spawn(unsigned chance, unsigned draw) {
    return session_field_controls().encounters.layout.spawn(chance, draw);
}

int session_formation_order(unsigned char* order, unsigned count) {
    return Layout::prioritize(std::span{order, count}, formation_large);
}

int session_formation_party(unsigned slot, FormationPoint origin, FormationPoint offset, unsigned facing, unsigned flip,
                            unsigned capacity) {
    const auto layout = session_field_controls().encounters.layout;
    Layout::Point last{};
    const auto reach = static_cast<unsigned>(formation_large(slot));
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

int session_formation_enemy(unsigned slot, FormationPoint origin, FormationPoint offset, unsigned facing,
                            unsigned probes, unsigned reach) {
    const auto layout = session_field_controls().encounters.layout;
    return layout.enemy(
        point(origin), point(offset), facing, probes,
        [](unsigned i) {
            const auto delta = formation_spiral(i);
            return Layout::Point{static_cast<double>(delta.x), static_cast<double>(delta.y)};
        },
        [=](Layout::Point pos) {
            FormationPoint at{};
            return project(pos, at) && formation_enemy_probe(slot, at, reach) && clear(true, slot, slot, at, reach);
        });
}

void session_battle_lineup(unsigned encounter, FormationPoint origin) {
    session_battle_party().begin(encounter, point(origin));
}

int session_battle_position(unsigned character, unsigned slot, FormationPoint offset, unsigned direction,
                            FormationPoint* output) {
    auto& party = session_battle_party();
    const auto position = party.place(character, slot, point(offset), direction);
    if (project(position, *output)) return 1;
    party.members.pop_back();
    return 0;
}

GatherState session_gather_state() {
    const auto& gather = session_battle_party().gather;
    FormationPoint origin{};
    if (!project(gather.origin, origin)) return {};
    return {gather.active, static_cast<unsigned>(gather.mode), gather.slot, origin};
}

void session_gather_begin(unsigned mode, int x, int y) {
    session_battle_party().gather.begin(static_cast<bof3::PartyGather::Mode>(mode), point({x, y}));
}

void session_gather_stop() {
    session_battle_party().gather.stop();
}

void session_gather_cursor(unsigned slot) {
    session_battle_party().gather.slot = slot;
}

GatherPlan session_gather(GatherFrame frame) {
    using Gather = bof3::PartyGather;
    using Action = Gather::Action;
    const auto& gather = session_battle_party().gather;
    const auto slot = gather.slot;
    if (gather.mode > Gather::Mode::Drop || slot >= std::numeric_limits<unsigned>::digits) return {};
    const auto plan = gather.advance({frame.count, point(frame.leader), frame.forward != 0,
                                      (frame.skipped & (1U << slot)) != 0, slot && (frame.skipped & (1U << (slot - 1))),
                                      frame.previous_ready != 0, frame.leader_ready != 0});
    unsigned row = 0;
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
