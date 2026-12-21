#include "roster.h"

#include <bof3/roster.hpp>
#include <bof3/types.hpp>

using bof3::usize;

namespace {
using Orders = bof3::PartyRoster::Orders<bof3::u8>;
Orders import_orders(RosterOrders rows) {
    return {{rows.field, rows.capacity}, {rows.battle, rows.capacity}, rows.active, rows.empty};
}
} // namespace

bof3::u32 roster_count(const bof3::u8* order, bof3::u32 size, bof3::u8 empty) {
    return static_cast<bof3::u32>(Orders::count({order, size}, empty));
}

bof3::u32 roster_add(RosterOrders rows, bof3::u8 id, const bof3::u8* locked) {
    using Placement = bof3::PartyRoster::Placement;
    static_assert(static_cast<bof3::i32>(Placement::Appended) == ROSTER_APPENDED &&
                  static_cast<bof3::i32>(Placement::Full) == ROSTER_FULL &&
                  static_cast<bof3::i32>(Placement::Replaced) == ROSTER_REPLACED);
    return static_cast<bof3::u32>(session_roster().add(import_orders(rows), id, {locked, locked ? rows.capacity : 0u}));
}

bof3::i32 roster_remove(RosterOrders rows, bof3::u8 id, void (*select)(bof3::u32), void (*move)(bof3::u32)) {
    return import_orders(rows).remove(
        id, [select](usize i) { select(static_cast<bof3::u32>(i)); },
        [move](usize i) { move(static_cast<bof3::u32>(i)); });
}

bof3::u32 roster_formation(bof3::u32 remaining, bof3::u32 formation) {
    return session_roster().formation(remaining, formation);
}

bof3::i32 roster_switch(bof3::i32 busy, const RosterFollower* followers, bof3::u32 count, const bof3::u8* allowed,
                        bof3::u32 allowed_count) {
    if (busy) return false;
    const auto& policy = session_roster();
    const std::span list{allowed, allowed_count};
    for (const auto& member : std::span{followers, count}) {
        if (!policy.can_follow(member.mode, member.step, std::ranges::contains(list, member.step))) return false;
    }
    return true;
}

void roster_exchange(RosterRow* first, RosterRow* second, bof3::i32 hold_position) {
    session_roster().exchange(*first, *second, hold_position != 0);
}

bof3::u32 roster_initiative(bof3::u32 active, bof3::u32 (*draw)(), bof3::u32 (*chance)(bof3::u32),
                            void (*mark)(bof3::u32)) {
    // The marker provider can enter the actor pool. Do not retain the world's controls across it.
    const auto initiative = session_roster().initiative;
    const auto result = initiative.roll(
        active, draw, [chance](usize i) { return chance(static_cast<bof3::u32>(i)); },
        [mark](usize i) { mark(static_cast<bof3::u32>(i)); });
    return static_cast<bof3::u32>(result);
}
