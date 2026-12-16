#include "roster.h"

#include <bof3/roster.hpp>

namespace {
using Orders = bof3::PartyRoster::Orders<unsigned char>;
Orders import_orders(RosterOrders rows) {
    return {{rows.field, rows.capacity}, {rows.battle, rows.capacity}, rows.active, rows.empty};
}
} // namespace

unsigned roster_count(const unsigned char* order, unsigned size, unsigned char empty) {
    return static_cast<unsigned>(Orders::count({order, size}, empty));
}

unsigned roster_add(RosterOrders rows, unsigned char id, const unsigned char* locked) {
    using Placement = bof3::PartyRoster::Placement;
    static_assert(static_cast<int>(Placement::Appended) == ROSTER_APPENDED &&
                  static_cast<int>(Placement::Full) == ROSTER_FULL &&
                  static_cast<int>(Placement::Replaced) == ROSTER_REPLACED);
    return static_cast<unsigned>(session_roster().add(import_orders(rows), id, {locked, locked ? rows.capacity : 0u}));
}

int roster_remove(RosterOrders rows, unsigned char id, void (*select)(unsigned), void (*move)(unsigned)) {
    return import_orders(rows).remove(
        id, [select](std::size_t i) { select(static_cast<unsigned>(i)); },
        [move](std::size_t i) { move(static_cast<unsigned>(i)); });
}

unsigned roster_formation(unsigned remaining, unsigned formation) {
    return session_roster().formation(remaining, formation);
}

int roster_switch(int busy, const RosterFollower* followers, unsigned count, const unsigned char* allowed,
                  unsigned allowed_count) {
    if (busy) return false;
    const auto& policy = session_roster();
    const std::span list{allowed, allowed_count};
    for (const auto& member : std::span{followers, count}) {
        if (!policy.can_follow(member.mode, member.step, std::ranges::contains(list, member.step))) return false;
    }
    return true;
}

void roster_exchange(RosterRow* first, RosterRow* second, int hold_position) {
    session_roster().exchange(*first, *second, hold_position != 0);
}

unsigned roster_initiative(unsigned active, unsigned (*draw)(), unsigned (*chance)(unsigned), void (*mark)(unsigned)) {
    // The marker provider can enter the actor pool. Do not retain the world's controls across it.
    const auto initiative = session_roster().initiative;
    const auto result = initiative.roll(
        active, draw, [chance](std::size_t i) { return chance(static_cast<unsigned>(i)); },
        [mark](std::size_t i) { mark(static_cast<unsigned>(i)); });
    return static_cast<unsigned>(result);
}
