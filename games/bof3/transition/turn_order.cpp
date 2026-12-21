#include <bof3/combat_formulas.hpp>
#include <bof3/types.hpp>

#include "session_combat.h"
#include "session_turn_order.h"

#include <array>

using bof3::i16;
using bof3::i8;
using bof3::u16;
using bof3::u8;

namespace {
using Policy = bof3::TurnOrder;

static_assert(static_cast<bof3::i32>(Policy::Side::Party) == TURN_SIDE_PARTY &&
              static_cast<bof3::i32>(Policy::Side::Enemy) == TURN_SIDE_ENEMY);
} // namespace

bof3::i32 session_turn_order_able(bof3::i32 side, bof3::i32 present, bof3::u32 status) {
    const auto policy_side = side == TURN_SIDE_ENEMY ? Policy::Side::Enemy : Policy::Side::Party;
    return session_combat().turns.able(policy_side, present != 0, static_cast<u16>(status)) ? 1 : 0;
}

bof3::u32 session_turn_order_threshold(bof3::u32 level, bof3::u32 table, const volatile bof3::u8* thresholds,
                                       bof3::u32 count) {
    using Byte = u8;
    std::array<Byte, Policy::kThresholdCount * 2> values{};
    if (!thresholds || count != values.size()) return Policy::kThresholdCount - 1u;
    for (bof3::u32 i = 0; i < count; ++i) values[i] = thresholds[i];
    return session_combat().turns.threshold(static_cast<Byte>(level), table, values);
}

bof3::i32 session_turn_order_party_speed(bof3::u32 agility, bof3::u32 command_type, bof3::u32 ability_type,
                                         bof3::u32 multiplier) {
    const auto speed =
        session_combat().turns.party_speed({static_cast<u16>(agility), static_cast<u16>(multiplier),
                                            static_cast<u8>(command_type), static_cast<u8>(ability_type)});
    return static_cast<bof3::i32>(speed);
}

bof3::i32 session_turn_order_enemy_speed(bof3::u32 agility, bof3::i32 roll) {
    return static_cast<bof3::i32>(
        session_combat().turns.enemy_speed({static_cast<u16>(agility), static_cast<i8>(roll)}));
}

struct TurnOrderThresholds session_turn_order_preemptive(const bof3::u16* agility, bof3::u32 count) {
    const auto thresholds = session_combat().turns.preemptive_thresholds({agility, count});
    return {thresholds.average, thresholds.maximum};
}

void session_turn_order_sort(struct TurnOrderRank* ranks, bof3::u32 count) {
    // Only the pinned C provider has a fixed rank buffer. The public policy
    // accepts spans of any length, including large total-conversion parties.
    std::array<Policy::Rank, TURN_PROVIDER_RANKS> ordering{};
    if (!ranks || count < 2 || count > ordering.size()) return;
    for (bof3::u32 i = 0; i < count; ++i) {
        ordering[i] = {static_cast<i16>(ranks[i].value), static_cast<u16>(ranks[i].index)};
    }
    const auto& policy = session_combat().turns;
    policy.sort_ranks({ordering.data(), count});
    for (bof3::u32 i = 0; i < count; ++i) {
        ranks[i] = {static_cast<bof3::i32>(ordering[i].value), static_cast<bof3::u32>(ordering[i].index)};
    }
}
