#pragma once

// Internal helpers shared between scaling/formulas.cpp, scaling/formulas_combat.cpp, and scaling/formulas_enemy.cpp.

#include <engine/sim/scaling/formulas.hpp>

namespace sim::scaling {

[[nodiscard]] const ScalingConfig& ResolveConfig(const ScalingConfig* cfg) noexcept;

[[nodiscard]] constexpr double EvalPercentMult(core::i64 pct) noexcept {
    return static_cast<double>(pct) / static_cast<double>(kPercent);
}

[[nodiscard]] inline bool HasLevelChanged(bool skip_level, int base_level, int effective_level) noexcept {
    return !skip_level && base_level > 0 && effective_level > 0 && effective_level != base_level;
}

[[nodiscard]] inline bool IsBossScaledTarget(bool is_boss, EnemyEncounterTier eff_tier,
                                             EnemyEncounterTier raw_tier) noexcept {
    return IsBossEncounterTier(eff_tier) || (is_boss && raw_tier != EnemyEncounterTier::ScriptedEvent);
}

[[nodiscard]] inline double EnemyCurveStatMult(const ScaleCurveProfile& profile, EnemyStatKind kind) noexcept {
    if (kind == EnemyStatKind::Hp) {
        return profile.enemy_stat_mult * profile.enemy_hp_mult;
    }
    if (kind == EnemyStatKind::Defense) {
        return (1.0 + (kDefenseMultDamp * (profile.enemy_stat_mult - 1.0))) * profile.enemy_def_mult;
    }
    return profile.enemy_stat_mult;
}

[[nodiscard]] double WorldTierEnemyMult(int world_tier, int party_avg_level, int effective_level, int max_level,
                                        bool is_boss, int boss_scaling_mode, EnemyStatKind kind,
                                        const ScalingConfig& cfg, bool for_ability = false) noexcept;

[[nodiscard]] double EvalEnemyAbilityLevelMult(int base_level, int effective_level, bool is_boss,
                                               EnemyEncounterTier tier, int boss_scaling_mode,
                                               const ScalingConfig* cfg = nullptr) noexcept;

} // namespace sim::scaling
