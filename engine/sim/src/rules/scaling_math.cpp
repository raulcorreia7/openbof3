#include <engine/sim/scaling_math.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace sim {
namespace {

inline constexpr i64 kPercent = 100;
inline constexpr i64 kHalfPercent = kPercent / 2;
inline constexpr i64 kQuarterPercent = kPercent / 4;
inline constexpr i64 kOverflowQuarterDivisor = 4;
inline constexpr f64 kDefaultStatCap = 200.0;
inline constexpr f64 kStatSurgeEarlyFrac = 0.25;
inline constexpr f64 kStatSurgeLateFrac = 1.15;
inline constexpr f64 kStatSurgeMidExp = 2.25;
inline constexpr f64 kStatSurgeLateExp = 0.78;
inline constexpr f64 kStatRevampedEarlyFrac = 0.30;
inline constexpr f64 kStatRevampedLateFrac = 1.10;
inline constexpr f64 kStatRevampedMidBoost = 0.65;
inline constexpr f64 kStatRevampedLateExp = 0.70;
inline constexpr StageCurveSpec kLevelCurveSurge{
    .knee_early = 18.0,
    .knee_late = 60.0,
    .mid_boost = 0.85,
    .mid_exp = 2.10,
    .late_exp = 0.78,
};
inline constexpr StageCurveSpec kLevelCurveRevamped{
    .knee_early = 20.0,
    .knee_late = 65.0,
    .mid_boost = 0.55,
    .mid_exp = 1.85,
    .late_exp = 0.72,
};

[[nodiscard]] i64 ApplyPercentFactor(i64 value, i64 factor) noexcept {
    if (value <= 0 || factor == kPercent) return value;
    if (factor <= 0) return 0;
    constexpr i64 kMax = std::numeric_limits<i64>::max();
    if (value > (kMax - kHalfPercent) / factor) return kMax;
    return (value * factor + kHalfPercent) / kPercent;
}

[[nodiscard]] i64 ClampRoundedRatio(i64 value, f64 ratio, f64 exponent, i64 floor_val, i64 ceiling) noexcept {
    const f64 raw = static_cast<f64>(value) * std::pow(ratio, exponent);
    if (!std::isfinite(raw)) return raw > 0.0 ? ceiling : floor_val;
    if (raw >= static_cast<f64>(ceiling)) return ceiling;
    if (raw <= static_cast<f64>(floor_val)) return floor_val;
    return std::clamp<i64>(static_cast<i64>(std::llround(raw)), floor_val, ceiling);
}

[[nodiscard]] i64 ComputeStatDelta(i64 eff_stat, i64 divisor, i64 mag) noexcept {
    if (eff_stat <= 0) return 0;
    const i64 half_div = divisor / 2;
    constexpr i64 kMax = std::numeric_limits<i64>::max();
    if (eff_stat > (kMax - half_div) / mag) return kMax / kOverflowQuarterDivisor;
    return (eff_stat * mag + half_div) / divisor;
}

} // namespace

i32 PityAccumulator::Threshold() const noexcept {
    return EvalPityThreshold(base_chance, ceiling, consecutive_misses, step, max_misses);
}

bool PityAccumulator::RecordRoll(i32 roll) noexcept {
    if (roll < Threshold()) {
        consecutive_misses = 0u;
        return true;
    }
    if (consecutive_misses < std::numeric_limits<u32>::max()) {
        ++consecutive_misses;
    }
    return false;
}

StageCurveSpec StatCurveSpec(f64 soft_cap_val, ScaleCurve curve) noexcept {
    const f64 base = (std::isfinite(soft_cap_val) && soft_cap_val > 0.0) ? soft_cap_val : kDefaultStatCap;
    if (curve == ScaleCurve::Surge) {
        return StageCurveSpec{
            .knee_early = base * kStatSurgeEarlyFrac,
            .knee_late = base * kStatSurgeLateFrac,
            .mid_boost = 1.00,
            .mid_exp = kStatSurgeMidExp,
            .late_exp = kStatSurgeLateExp,
        };
    }
    return StageCurveSpec{
        .knee_early = base * kStatRevampedEarlyFrac,
        .knee_late = base * kStatRevampedLateFrac,
        .mid_boost = kStatRevampedMidBoost,
        .mid_exp = 2.00,
        .late_exp = kStatRevampedLateExp,
    };
}

StageCurveSpec LevelCurveSpec(ScaleCurve curve) noexcept {
    if (curve == ScaleCurve::Surge) {
        return kLevelCurveSurge;
    }
    return kLevelCurveRevamped;
}

f64 EvalStageCurve(f64 x, const StageCurveSpec& spec) noexcept {
    if (x <= 0.0 || !std::isfinite(x)) return 0.0;
    const f64 k1 = spec.knee_early;
    const f64 k2 = spec.knee_late;
    if (k1 <= 0.0 || k2 <= k1 || x <= k1) return x;
    const f64 span = k2 - k1;
    if (x <= k2) {
        const f64 u = (x - k1) / span;
        return k1 + (span * (u + (spec.mid_boost * std::pow(u, spec.mid_exp))));
    }
    const f64 f2 = k1 + (span * (1.0 + spec.mid_boost));
    const f64 s2 = 1.0 + (spec.mid_boost * spec.mid_exp);
    const f64 v = (x - k2) / k2;
    const f64 late_exp = spec.late_exp > 0.0 ? spec.late_exp : 1.0;
    return f2 + ((s2 * k2 / late_exp) * (std::pow(1.0 + v, late_exp) - 1.0));
}

i64 SoftCap(i64 raw, i64 cap, i32 post_cap_efficiency_pct, i32 full_pct) noexcept {
    if (raw <= 0) return 0;
    if (full_pct <= 0 || cap <= 0 || raw <= cap || post_cap_efficiency_pct >= full_pct) return raw;
    if (post_cap_efficiency_pct <= 0) return cap;
    const i64 excess = raw - cap;
    return cap + ((excess * static_cast<i64>(post_cap_efficiency_pct)) / full_pct);
}

i64 EvalEffectiveStat(i64 raw, i64 cap, ScaleCurve curve) noexcept {
    if (raw <= 0) return 0;
    if (curve == ScaleCurve::Classic) return SoftCap(raw, cap);
    const f64 curved = EvalStageCurve(static_cast<f64>(raw), StatCurveSpec(static_cast<f64>(cap), curve));
    if (!std::isfinite(curved) || curved <= 0.0) return 0;
    constexpr i64 kSafeMax = std::numeric_limits<i64>::max() / 4;
    if (curved >= static_cast<f64>(kSafeMax)) return kSafeMax;
    return std::llround(curved);
}

i32 EvalAdvantageEdgePct(i32 setting_pct, i32 max_edge_pct) noexcept {
    if (max_edge_pct <= 0) return 0;
    const i64 wide = static_cast<i64>(setting_pct);
    const i64 mag = wide < 0 ? -wide : wide;
    if (mag == 0) return 0;
    constexpr i64 kMax = std::numeric_limits<i64>::max();
    if (mag > (kMax - kHalfPercent) / max_edge_pct) return max_edge_pct;
    const i64 edge = (mag * max_edge_pct + kHalfPercent) / kPercent;
    return static_cast<i32>(std::min<i64>(edge, max_edge_pct));
}

i64 ApplyAdvantageEdge(i64 sym_pct, bool favored, i32 setting_pct, i32 extra_edge_pct) noexcept {
    if (!favored || sym_pct <= 0) return sym_pct;
    const i32 edge = EvalAdvantageEdgePct(setting_pct) + std::max<i32>(0, extra_edge_pct);
    if (edge <= 0) return sym_pct;
    return ApplyPercentFactor(sym_pct, kPercent + edge);
}

i32 EvalComebackBonusPct(i64 current_hp, i64 max_hp, bool favored, ScaleCurve curve) noexcept {
    if (curve == ScaleCurve::Classic || !favored || max_hp <= 0 || current_hp <= 0) return 0;
    if (current_hp > max_hp / kOverflowQuarterDivisor) return 0;
    const f64 deficit = 1.0 - ((4.0 * static_cast<f64>(current_hp)) / static_cast<f64>(max_hp));
    const f64 peak = curve == ScaleCurve::Surge ? 20.0 : 12.0;
    return static_cast<i32>(std::llround(peak * deficit * deficit));
}

i64 ScaleCombatPercent(i64 raw_stat, i64 cap, i64 divisor, i32 setting_pct, bool favored, ScaleCurve curve,
                       i32 extra_edge_pct, i32 comeback_pct, i64 min_sym_pct) noexcept {
    if (setting_pct == 0 || divisor <= 0) return kPercent;
    const i64 eff_stat = EvalEffectiveStat(raw_stat, cap, curve);
    const i64 wide = static_cast<i64>(setting_pct);
    const i64 mag = wide < 0 ? -wide : wide;
    const i64 delta = ComputeStatDelta(eff_stat, divisor, mag);
    const i64 sym_pct = setting_pct > 0 ? (kPercent + delta) : std::max<i64>(kPercent - delta, min_sym_pct);
    return ApplyAdvantageEdge(sym_pct, favored, setting_pct, extra_edge_pct + std::max<i32>(0, comeback_pct));
}

i64 ScaleRelativeLevel(i64 value, i64 target_level, i64 base_level, f64 exponent, ScaleCurve curve, i64 floor_val,
                       i64 ceiling) noexcept {
    if (value <= 0 || target_level <= 0 || base_level <= 0) return value;
    if (curve == ScaleCurve::Classic) {
        const f64 ratio = static_cast<f64>(target_level) / static_cast<f64>(base_level);
        return ClampRoundedRatio(value, ratio, exponent, floor_val, ceiling);
    }
    const StageCurveSpec spec = LevelCurveSpec(curve);
    const f64 eff_target = EvalStageCurve(static_cast<f64>(target_level), spec);
    const f64 eff_base = EvalStageCurve(static_cast<f64>(base_level), spec);
    if (eff_base <= 0.0) return value;
    return ClampRoundedRatio(value, eff_target / eff_base, exponent, floor_val, ceiling);
}

i64 EvalTrueHit2rn(i64 pct) noexcept {
    const i64 p = std::clamp<i64>(pct, 0, kPercent);
    if (p <= kHalfPercent) return ((p * p) + kQuarterPercent) / kHalfPercent;
    const i64 inv = kPercent - p;
    return kPercent - (((inv * inv) + kQuarterPercent) / kHalfPercent);
}

f64 EvalRationalMitigation(f64 stat, f64 k_scale) noexcept {
    if (!std::isfinite(stat) || !std::isfinite(k_scale) || stat <= 0.0 || k_scale <= 0.0) return 0.0;
    return stat / (stat + k_scale);
}

i32 EvalPityThreshold(i32 base_chance, i32 ceiling, u32 misses, i32 step, u32 max_misses) noexcept {
    if (ceiling <= 0) return 0;
    const i32 base = std::clamp(base_chance, 0, ceiling);
    if (max_misses == 0u || misses == 0u) return base;
    if (misses >= max_misses) return ceiling;
    if (step <= 0) return base;
    const i64 bonus = static_cast<i64>(misses) * static_cast<i64>(step);
    return static_cast<i32>(std::min<i64>(static_cast<i64>(ceiling), static_cast<i64>(base) + bonus));
}

} // namespace sim
