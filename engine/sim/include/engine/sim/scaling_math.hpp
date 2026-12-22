#pragma once

// Composable progression curves, advantage/comeback scaling, 2RN hit smoothing,
// rational mitigation, and bad-luck protection (PRD/BLP) pity tracking.

#include <engine/base/scalars.hpp>

namespace sim {

using namespace core;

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

struct PityAccumulator {
    u32 consecutive_misses = 0u;
    i32 base_chance = 0;
    i32 ceiling = 100;
    i32 step = 10;
    u32 max_misses = 10u;

    [[nodiscard]] i32 threshold() const noexcept;
    bool record_roll(i32 roll) noexcept;
    void reset() noexcept { consecutive_misses = 0u; }
};

[[nodiscard]] StageCurveSpec stat_curve_spec(f64 soft_cap_val, ScaleCurve curve) noexcept;
[[nodiscard]] StageCurveSpec level_curve_spec(ScaleCurve curve) noexcept;

// C1-continuous 3-stage curve:
//   [0, knee_early]: 1:1 early ramp
//   (knee_early, knee_late]: accelerating power-law mid-to-late surge
//   (knee_late, inf): sub-quadratic soft landing keeping endgame bounded
[[nodiscard]] f64 eval_stage_curve(f64 x, const StageCurveSpec& spec) noexcept;

[[nodiscard]] i64 soft_cap(i64 raw, i64 cap, i32 post_cap_efficiency_pct = 50, i32 full_pct = 100) noexcept;
[[nodiscard]] i64 eval_effective_stat(i64 raw, i64 cap, ScaleCurve curve) noexcept;

[[nodiscard]] i32 eval_advantage_edge_pct(i32 setting_pct, i32 max_edge_pct = 10) noexcept;
[[nodiscard]] i64 apply_advantage_edge(i64 sym_pct, bool favored, i32 setting_pct, i32 extra_edge_pct = 0) noexcept;
[[nodiscard]] i32 eval_comeback_bonus_pct(i64 current_hp, i64 max_hp, bool favored, ScaleCurve curve) noexcept;

[[nodiscard]] i64 scale_combat_percent(i64 raw_stat, i64 cap, i64 divisor, i32 setting_pct, bool favored,
                                       ScaleCurve curve, i32 extra_edge_pct = 0, i32 comeback_pct = 0,
                                       i64 min_sym_pct = 1) noexcept;

[[nodiscard]] i64 scale_relative_level(i64 value, i64 target_level, i64 base_level, f64 exponent, ScaleCurve curve,
                                       i64 floor_val, i64 ceiling) noexcept;

// Symmetric 2RN S-curve mapping [0, 100] -> [0, 100].
[[nodiscard]] i64 eval_true_hit_2rn(i64 pct) noexcept;

// Hyperbolic diminishing-returns mitigation in [0, 1).
[[nodiscard]] f64 eval_rational_mitigation(f64 stat, f64 k_scale) noexcept;

[[nodiscard]] i32 eval_pity_threshold(i32 base_chance, i32 ceiling, u32 misses, i32 step, u32 max_misses) noexcept;

} // namespace sim
