#include "formulas_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <mutex>

namespace sim::scaling {
namespace {

constexpr core::i64 kStatCapDivisor = 4;

struct ActiveConfigStore {
    std::mutex mutex{};
    std::atomic<core::u64> generation{1u};
    ScalingConfig config = DefaultScalingConfig();
};

ActiveConfigStore& ConfigStore() noexcept {
    static ActiveConfigStore store{};
    return store;
}

[[nodiscard]] double EvalDragonTrialProgression(int tier, int party_avg_level, int max_level,
                                                const ScalingConfig& cfg) noexcept {
    if (tier <= kWorldTierNeutral || party_avg_level <= kMaxLevelClassic || max_level <= kMaxLevelClassic) {
        return 1.0;
    }
    const int max_t = std::max(1, cfg.dragon_tier.max_tier);
    const double t_frac = static_cast<double>(std::min(tier, max_t)) / static_cast<double>(max_t);
    const auto over = static_cast<double>(party_avg_level - kMaxLevelClassic);
    const double knee = std::max(1.0, cfg.dragon_tier.post_game_log_knee);
    return 1.0 + (cfg.dragon_tier.post_game_log_coeff * std::log(1.0 + (over / knee)) * t_frac);
}

} // namespace

const ScalingConfig& ResolveConfig(const ScalingConfig* cfg) noexcept {
    return cfg != nullptr ? *cfg : ActiveScalingConfig();
}

const ScalingConfig& ActiveScalingConfig() noexcept {
    thread_local core::u64 cached_generation = 0u;
    thread_local ScalingConfig cached_config = DefaultScalingConfig();
    auto& store = ConfigStore();
    const core::u64 current_gen = store.generation.load(std::memory_order_acquire);
    if (cached_generation != current_gen) {
        std::scoped_lock lock(store.mutex);
        cached_config = store.config;
        cached_generation = store.generation.load(std::memory_order_acquire);
    }
    return cached_config;
}

void SetActiveScalingConfig(const ScalingConfig& config) noexcept {
    auto& store = ConfigStore();
    std::scoped_lock lock(store.mutex);
    store.config = config;
    store.generation.fetch_add(1u, std::memory_order_release);
}

void ResetActiveScalingConfig() noexcept {
    SetActiveScalingConfig(DefaultScalingConfig());
}

double WorldTierEnemyMult(int world_tier, int party_avg_level, int effective_level, int max_level, bool is_boss,
                          int boss_scaling_mode, EnemyStatKind kind, const ScalingConfig& cfg,
                          bool for_ability) noexcept {
    if (world_tier == kWorldTierNeutral) return 1.0;
    const WorldTierProfile p = EvalWorldTierProfile(
        world_tier, ResolvePartyAvgLevelForWorldTier(party_avg_level, effective_level), max_level, &cfg);
    if (for_ability) return p.ability_mult;
    double base = p.core_mult;
    switch (kind) {
    case EnemyStatKind::Hp:
        base = p.hp_mult;
        break;
    case EnemyStatKind::Ap:
        base = p.ap_mult;
        break;
    case EnemyStatKind::Defense:
        base = p.def_mult;
        break;
    case EnemyStatKind::Agility:
        base = p.agi_mult;
        break;
    case EnemyStatKind::Power:
    case EnemyStatKind::Intelligence:
    default:
        break;
    }
    return base * cfg.BossDtStatMult(world_tier, is_boss, kind, boss_scaling_mode);
}

double EvalEnemyAbilityLevelMult(int base_level, int effective_level, bool is_boss, EnemyEncounterTier tier,
                                 int boss_scaling_mode, const ScalingConfig* cfg) noexcept {
    if (base_level <= 0 || effective_level <= 0 || effective_level == base_level) return 1.0;
    bool skip_level = false;
    const EnemyEncounterTier eff_tier = EffectiveEnemyTierForScaling(tier, is_boss, boss_scaling_mode, skip_level);
    const ScalingConfig& resolved = ResolveConfig(cfg);
    return skip_level ? 1.0 : EvalLevelRatio(effective_level, base_level, resolved.Tier(eff_tier).ability, &resolved);
}

core::i64 ScalingSystem::ResolveOnce(const ScalingPlan& plan) noexcept {
    if (plan.base_value == 0 && plan.flat_bonus == 0) return 0;
    const bool negative = plan.base_value < 0;
    const core::i64 ceiling = plan.max_ceiling > 0 ? plan.max_ceiling : kDamageCapUncapped;
    const auto abs_base = static_cast<double>(AbsClamped(plan.base_value, ceiling));
    const bool immune = (plan.stat_ratio_mult == 0.0) || (plan.curve_edge_mult == 0.0) ||
                        (plan.formation_mult == 0.0) || (plan.elemental_mult == 0.0) || (plan.triage_mult == 0.0);
    constexpr double kMinCombatModFloor = 0.25;
    const double combat_raw = 1.0 + (plan.stat_ratio_mult - 1.0) + (plan.curve_edge_mult - 1.0) +
                              (plan.formation_mult - 1.0) + (plan.elemental_mult - 1.0) + (plan.triage_mult - 1.0);
    const bool is_combat = plan.outcome == OutcomeKind::Damage || plan.outcome == OutcomeKind::Heal ||
                           plan.outcome == OutcomeKind::RestoreAp;
    double combat_mult = 0.0;
    if (!immune) {
        combat_mult = is_combat ? std::max(kMinCombatModFloor, combat_raw) : std::max(0.0, combat_raw);
    }
    const double macro_mult =
        plan.base_tier_mult * plan.boss_pressure_mult * plan.difficulty_bonus_mult * plan.economy_curve_mult;
    const double product =
        (abs_base * macro_mult * combat_mult * plan.crit_mult) + static_cast<double>(plan.flat_bonus);
    if (!std::isfinite(product) || product <= 0.0) return 0;
    if (product >= static_cast<double>(ceiling)) return negative ? -ceiling : ceiling;
    const core::i64 rounded = ClampResult(std::llround(product), plan.min_floor, ceiling);
    return negative ? -rounded : rounded;
}

core::i64 SafeScale(core::i64 value, double factor, core::i64 min_floor, core::i64 max_ceiling) noexcept {
    if (value <= 0) return value;
    if (std::isnan(factor) || factor <= 0.0) return std::clamp<core::i64>(0, min_floor, max_ceiling);
    if (!std::isfinite(factor)) return max_ceiling;
    const double scaled = static_cast<double>(value) * factor;
    if (!std::isfinite(scaled) || scaled >= static_cast<double>(max_ceiling)) return max_ceiling;
    if (scaled <= static_cast<double>(min_floor)) return min_floor;
    return std::clamp<core::i64>(static_cast<core::i64>(std::llround(scaled)), min_floor, max_ceiling);
}

double EvalLevelRatio(int target_level, int base_level, double exponent, const ScalingConfig* config) noexcept {
    if (target_level <= 0 || base_level <= 0 || target_level == base_level) return 1.0;
    const ScalingConfig& cfg = ResolveConfig(config);
    const double ratio = cfg.EffectiveGrowthLevel(static_cast<double>(target_level)) /
                         cfg.EffectiveGrowthLevel(static_cast<double>(base_level));
    const double factor = std::pow(ratio, exponent);
    return (std::isfinite(factor) && factor > 0.0) ? factor : 1.0;
}

double EvalHyperbolicBonus(double stat, double max_bonus_pct, double half_k, core::i32 slider_pct) noexcept {
    if (stat <= 0.0 || max_bonus_pct <= 0.0 || half_k <= 0.0 || slider_pct == 0 || !std::isfinite(stat)) return 0.0;
    const double mag = std::min(std::abs(static_cast<double>(slider_pct)) / static_cast<double>(kPercent),
                                kMaxSettingFactorForHyperbolic);
    return EvalHyperbolicCap(stat, max_bonus_pct, half_k) * mag;
}

core::i64 EvalOpposedRatio(double atk, double def, core::i32 slider_pct, core::i64 min_pct,
                           core::i64 max_pct) noexcept {
    if (slider_pct == 0 || atk <= 0.0 || def <= 0.0 || !std::isfinite(atk) || !std::isfinite(def)) return kPercent;
    const auto anchor = static_cast<double>(kOpposedAnchor);
    const double ratio = (atk + anchor) / (def + anchor);
    const double mag = std::min(1.0, std::abs(static_cast<double>(slider_pct)) / kOpposedStrengthDivisor);
    const double weighted = std::pow(ratio, slider_pct > 0 ? mag : -mag);
    if (!std::isfinite(weighted) || weighted <= 0.0) return kPercent;
    return ScalingSystem::ClampResult(std::llround(weighted * static_cast<double>(kPercent)), min_pct, max_pct);
}

WorldTierProfile EvalWorldTierProfile(int raw_tier, int party_avg_level, int max_level,
                                      const ScalingConfig* config) noexcept {
    const ScalingConfig& cfg = ResolveConfig(config);
    const DragonTierTuning& dt = cfg.dragon_tier;
    const int t = std::clamp(raw_tier, kWorldTierMin, std::clamp(dt.max_tier, 1, kWorldTierMax));
    if (t == kWorldTierNeutral) return WorldTierProfile{};
    const auto e = static_cast<double>(t);
    const double pressure = EvalDragonTrialProgression(t, party_avg_level, max_level, cfg);
    const double sqrt_pressure = std::sqrt(pressure);
    return WorldTierProfile{
        .tier = t,
        .enemy_level_bias = EvalWorldTierLevelBias(t, party_avg_level),
        .hp_mult = std::pow(dt.hp_base, e) * pressure,
        .ap_mult = std::pow(dt.ap_base, e) * sqrt_pressure,
        .core_mult = std::pow(dt.core_base, e) * sqrt_pressure,
        .def_mult = std::pow(dt.def_base, e),
        .agi_mult = std::pow(dt.agi_base, e),
        .ability_mult = std::pow(dt.ability_base, e) * sqrt_pressure,
        .exp_mult = std::pow(dt.exp_base, e),
        .currency_mult = std::pow(dt.currency_base, e),
        .pack_delta = t / std::max(1, dt.pack_divisor),
        .rate_bonus_pct = t * dt.rate_bonus_per_tier,
        .party_offense_mult = std::pow(dt.party_offense_base, e),
        .party_defense_mult = std::pow(dt.party_defense_base, e),
        .party_heal_mult = std::pow(dt.party_heal_base, e),
        .party_growth_bonus_pct = static_cast<core::i32>(
            std::llround((std::pow(dt.party_growth_base, e) - 1.0) * static_cast<double>(kPercent))),
        .party_buff_bonus_pct = dt.party_buff_pct_per_tier * e,
        .party_crit_bonus_pct = static_cast<core::i32>(std::llround(dt.party_crit_pct_per_tier * e)),
        .party_agi_mult = std::pow(dt.party_agi_base, e),
        .party_ap_cost_mult = std::pow(dt.party_ap_cost_base, e),
    };
}

core::i64 EvalEffectiveStat(core::i64 raw, core::i64 soft_cap, ScaleCurve curve, const ScalingConfig* config) noexcept {
    if (raw <= 0) return 0;
    if (soft_cap <= 0 || raw <= soft_cap) return raw;
    if (curve == ScaleCurve::Off) return soft_cap + ((raw - soft_cap) / 2);
    const auto cap = static_cast<double>(soft_cap);
    const double tail_k = ResolveConfig(config).Curve(curve).stat_tail_k;
    const double curved = cap * (1.0 + (tail_k * std::log(1.0 + ((static_cast<double>(raw) - cap) / cap))));
    constexpr core::i64 kMaxSafeStat = std::numeric_limits<core::i64>::max() / kStatCapDivisor;
    if (!std::isfinite(curved) || curved >= static_cast<double>(kMaxSafeStat)) return kMaxSafeStat;
    return std::max<core::i64>(soft_cap, std::llround(curved));
}

} // namespace sim::scaling
