#include <bof3/combat_formulas.hpp>

#include "session_combat.h"
#include "session_turn_order.h"

#include <array>
#include <cstdint>

namespace {
using Policy = bof3::TurnOrder;

static_assert(static_cast<int>(Policy::Side::Party) == TURN_SIDE_PARTY &&
              static_cast<int>(Policy::Side::Enemy) == TURN_SIDE_ENEMY);
} // namespace

int session_turn_order_able(int side, int present, unsigned status) {
    const auto policy_side = side == TURN_SIDE_ENEMY ? Policy::Side::Enemy : Policy::Side::Party;
    return session_combat().turns.able(policy_side, present != 0, static_cast<std::uint16_t>(status)) ? 1 : 0;
}

unsigned session_turn_order_threshold(unsigned level, unsigned table, const volatile unsigned char* thresholds,
                                      unsigned count) {
    using Byte = std::uint8_t;
    std::array<Byte, Policy::kThresholdCount * 2> values{};
    if (!thresholds || count != values.size()) return Policy::kThresholdCount - 1u;
    for (unsigned i = 0; i < count; ++i) values[i] = thresholds[i];
    return session_combat().turns.threshold(static_cast<Byte>(level), table, values);
}

int session_turn_order_party_speed(unsigned agility, unsigned command_type, unsigned ability_type,
                                   unsigned multiplier) {
    const auto speed = session_combat().turns.party_speed(
        {static_cast<std::uint16_t>(agility), static_cast<std::uint16_t>(multiplier),
         static_cast<std::uint8_t>(command_type), static_cast<std::uint8_t>(ability_type)});
    return static_cast<int>(speed);
}

int session_turn_order_enemy_speed(unsigned agility, int roll) {
    return static_cast<int>(
        session_combat().turns.enemy_speed({static_cast<std::uint16_t>(agility), static_cast<std::int8_t>(roll)}));
}

struct TurnOrderThresholds session_turn_order_preemptive(const unsigned short* agility, unsigned count) {
    const auto thresholds = session_combat().turns.preemptive_thresholds({agility, count});
    return {thresholds.average, thresholds.maximum};
}

void session_turn_order_sort(struct TurnOrderRank* ranks, unsigned count) {
    // Only the pinned C provider has a fixed rank buffer. The public policy
    // accepts spans of any length, including large total-conversion parties.
    std::array<Policy::Rank, TURN_PROVIDER_RANKS> ordering{};
    if (!ranks || count < 2 || count > ordering.size()) return;
    for (unsigned i = 0; i < count; ++i) {
        ordering[i] = {static_cast<std::int16_t>(ranks[i].value), static_cast<std::uint16_t>(ranks[i].index)};
    }
    const auto& policy = session_combat().turns;
    policy.sort_ranks({ordering.data(), count});
    for (unsigned i = 0; i < count; ++i) {
        ranks[i] = {static_cast<int>(ordering[i].value), static_cast<unsigned>(ordering[i].index)};
    }
}
