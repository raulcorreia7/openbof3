#pragma once

#include <bof3/systems/battle/combat_resolver.hpp>

namespace bof3::battle::internal {

inline constexpr usize kStatusResistSlot = 6u;
inline constexpr u16 kBlockedLearnerStatusMask = static_cast<u16>(
    kBattleStatusParalyzed | kBattleStatusSleeping | kBattleStatusPetrified | kBattleStatusEgg | kBattleStatusKo);

} // namespace bof3::battle::internal
