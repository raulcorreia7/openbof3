#pragma once

// Composable progression curves, advantage/comeback scaling, 2RN hit smoothing,
// rational mitigation, and bad-luck protection (PRD/BLP) pity tracking.

#include <engine/core/scalars.hpp>

namespace sim {

using core::f64;
using core::i32;
using core::i64;
using core::u32;
using core::u8;

enum class ScaleCurve : u8 {
    Classic = 0,
    Revamped = 1,
    Surge = 2,
};

struct StageCurveSpec {
    f64 knee_early = 0.0;
    f64 knee_late = 0.0;
    f64 mid_boost = 0.0;
    f64 mid_exp = 1.0;
    f64 late_exp = 1.0;
};

inline constexpr i32 kDefaultPityCeilingPct = 100;
inline constexpr i32 kDefaultPityStepPct = 10;
inline constexpr u32 kDefaultPityMaxMisses = 10u;
inline constexpr i32 kDefaultPostCapEfficiencyPct = 50;
inline constexpr i32 kFullPercent = 100;
inline constexpr i32 kDefaultMaxAdvantageEdgePct = 10;

struct PityAccumulator {
    u32 consecutive_misses = 0u;
    i32 base_chance = 0;
    i32 ceiling = kDefaultPityCeilingPct;
    i32 step = kDefaultPityStepPct;
    u32 max_misses = kDefaultPityMaxMisses;

    [[nodiscard]] i32 Threshold() const noexcept;
    bool RecordRoll(i32 roll) noexcept;
    void Reset() noexcept { consecutive_misses = 0u; }
};

[[nodiscard]] StageCurveSpec StatCurveSpec(f64 soft_cap_val, ScaleCurve curve) noexcept;
[[nodiscard]] StageCurveSpec LevelCurveSpec(ScaleCurve curve) noexcept;

// C1-continuous 3-stage curve:
//   [0, knee_early]: 1:1 early ramp
//   (knee_early, knee_late]: accelerating power-law mid-to-late surge
//   (knee_late, inf): sub-quadratic soft landing keeping endgame bounded
[[nodiscard]] f64 EvalStageCurve(f64 x, const StageCurveSpec& spec) noexcept;

[[nodiscard]] i64 SoftCap(i64 raw, i64 cap, i32 post_cap_efficiency_pct = kDefaultPostCapEfficiencyPct,
                          i32 full_pct = kFullPercent) noexcept;
[[nodiscard]] i64 EvalEffectiveStat(i64 raw, i64 cap, ScaleCurve curve) noexcept;

[[nodiscard]] i32 EvalAdvantageEdgePct(i32 setting_pct, i32 max_edge_pct = kDefaultMaxAdvantageEdgePct) noexcept;
[[nodiscard]] i64 ApplyAdvantageEdge(i64 sym_pct, bool favored, i32 setting_pct, i32 extra_edge_pct = 0) noexcept;
[[nodiscard]] i32 EvalComebackBonusPct(i64 current_hp, i64 max_hp, bool favored, ScaleCurve curve) noexcept;

[[nodiscard]] i64 ScaleCombatPercent(i64 raw_stat, i64 cap, i64 divisor, i32 setting_pct, bool favored,
                                     ScaleCurve curve, i32 extra_edge_pct = 0, i32 comeback_pct = 0,
                                     i64 min_sym_pct = 1) noexcept;

[[nodiscard]] i64 ScaleRelativeLevel(i64 value, i64 target_level, i64 base_level, f64 exponent, ScaleCurve curve,
                                     i64 floor_val, i64 ceiling) noexcept;

// Symmetric 2RN S-curve mapping [0, 100] -> [0, 100].
[[nodiscard]] i64 EvalTrueHit2rn(i64 pct) noexcept;

// Hyperbolic diminishing-returns mitigation in [0, 1).
[[nodiscard]] f64 EvalRationalMitigation(f64 stat, f64 k_scale) noexcept;

[[nodiscard]] i32 EvalPityThreshold(i32 base_chance, i32 ceiling, u32 misses, i32 step, u32 max_misses) noexcept;

} // namespace sim
