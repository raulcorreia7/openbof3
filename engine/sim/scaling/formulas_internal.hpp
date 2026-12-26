#pragma once

// Internal helpers shared between scaling/formulas.cpp and scaling/formulas_combat.cpp.

#include <engine/sim/scaling/formulas.hpp>

namespace sim::scaling {

[[nodiscard]] const ScalingConfig& ResolveConfig(const ScalingConfig* cfg) noexcept;

[[nodiscard]] constexpr double EvalPercentMult(core::i64 pct) noexcept {
    return static_cast<double>(pct) / static_cast<double>(kPercent);
}

[[nodiscard]] double EvalEnemyAbilityLevelMult(int base_level, int effective_level, bool is_boss,
                                               EnemyEncounterTier tier, int boss_scaling_mode,
                                               const ScalingConfig* cfg = nullptr) noexcept;

} // namespace sim::scaling
