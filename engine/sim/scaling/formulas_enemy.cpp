#include "formulas_internal.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <utility>

namespace sim::scaling {
namespace {

constexpr core::usize kEnemyTypeOverrideSlots = 256U;
constexpr core::usize kEncounterOverrideSlots = 512U;
constexpr core::usize kFamilyOverrideSlots = 8U;

EnemyScalingOverride s_global_enemy_override{};
std::array<EnemyScalingOverride, kEnemyTypeOverrideSlots> s_enemy_type_overrides{};
std::array<EnemyScalingOverride, kEncounterOverrideSlots> s_encounter_overrides{};
std::array<EnemyScalingOverride, kFamilyOverrideSlots> s_family_overrides{};
std::atomic<bool> s_has_enemy_overrides{false};

[[nodiscard]] bool WantsBossPressure(bool is_boss, bool level_changed, int world_tier, ScaleCurve curve,
                                     EnemyStatKind kind) noexcept {
    return is_boss && (level_changed || world_tier > kWorldTierNeutral || curve != ScaleCurve::Off) &&
           (kind == EnemyStatKind::Hp || kind == EnemyStatKind::Power || kind == EnemyStatKind::Intelligence);
}

} // namespace

void SetGlobalEnemyScalingOverride(const EnemyScalingOverride& override_cfg) noexcept {
    EnemyScalingOverride entry = override_cfg;
    entry.active = true;
    s_global_enemy_override = entry;
    s_has_enemy_overrides.store(true, std::memory_order_release);
}

void SetEnemyTypeScalingOverride(core::u8 enemy_type, const EnemyScalingOverride& override_cfg) noexcept {
    EnemyScalingOverride entry = override_cfg;
    entry.active = true;
    s_enemy_type_overrides[enemy_type] = entry;
    s_has_enemy_overrides.store(true, std::memory_order_release);
}

void SetEncounterScalingOverride(int encounter_id, const EnemyScalingOverride& override_cfg) noexcept {
    if (std::cmp_less(encounter_id, 0) || std::cmp_greater_equal(encounter_id, kEncounterOverrideSlots)) {
        return;
    }
    EnemyScalingOverride entry = override_cfg;
    entry.active = true;
    s_encounter_overrides[static_cast<core::usize>(encounter_id)] = entry;
    s_has_enemy_overrides.store(true, std::memory_order_release);
}

void SetFamilyScalingOverride(EnemyFamily family, const EnemyScalingOverride& override_cfg) noexcept {
    const auto idx = static_cast<core::usize>(family);
    if (family == EnemyFamily::None || idx >= kFamilyOverrideSlots) {
        return;
    }
    EnemyScalingOverride entry = override_cfg;
    entry.active = true;
    s_family_overrides[idx] = entry;
    s_has_enemy_overrides.store(true, std::memory_order_release);
}

void ResetEnemyScalingOverrides() noexcept {
    s_global_enemy_override = EnemyScalingOverride{};
    s_enemy_type_overrides.fill(EnemyScalingOverride{});
    s_encounter_overrides.fill(EnemyScalingOverride{});
    s_family_overrides.fill(EnemyScalingOverride{});
    s_has_enemy_overrides.store(false, std::memory_order_release);
}

EnemyScalingOverride ResolveEnemyScalingOverride(int enemy_type, int encounter_id, EnemyFamily family) noexcept {
    EnemyScalingOverride combined{};
    if (!s_has_enemy_overrides.load(std::memory_order_acquire)) {
        return combined;
    }
    combined.Compose(s_global_enemy_override);
    const auto fam_idx = static_cast<core::usize>(family);
    if (family != EnemyFamily::None && fam_idx < kFamilyOverrideSlots) {
        combined.Compose(s_family_overrides[fam_idx]);
    }
    if (std::cmp_greater_equal(enemy_type, 0) && std::cmp_less(enemy_type, kEnemyTypeOverrideSlots)) {
        combined.Compose(s_enemy_type_overrides[static_cast<core::usize>(enemy_type)]);
    }
    if (std::cmp_greater_equal(encounter_id, 0) && std::cmp_less(encounter_id, kEncounterOverrideSlots)) {
        combined.Compose(s_encounter_overrides[static_cast<core::usize>(encounter_id)]);
    }
    return combined;
}

double EvalEnemyReferenceStat(EnemyStatKind kind, int level, const ScalingConfig* config) noexcept {
    const ScalingConfig& cfg = ResolveConfig(config);
    const EnemyReferenceTuning& ref = cfg.enemy_reference;
    const double g = cfg.EffectiveGrowthLevel(static_cast<double>(std::max(1, level)));
    const double mid_base = ref.linear_max_level + kEnemyLevelAnchor;
    switch (kind) {
    case EnemyStatKind::Hp:
        return ref.hp_coeff * std::pow(g, ref.hp_exp);
    case EnemyStatKind::Ap:
        return ref.ap_coeff * std::pow(g, ref.ap_exp);
    case EnemyStatKind::Power:
        return g <= mid_base ? (ref.pwr_low_slope * g)
                             : ((ref.pwr_low_slope * mid_base) + (ref.pwr_high_slope * (g - mid_base)));
    case EnemyStatKind::Defense:
        return ref.def_slope * g;
    case EnemyStatKind::Agility:
        return ref.agi_slope * g;
    case EnemyStatKind::Intelligence:
        return ref.int_coeff * std::pow(g, ref.int_exp);
    default:
        return g;
    }
}

double EvalEnemyStatLevelMult(core::i64 value, EnemyStatKind kind, int base_level, int effective_level,
                              EnemyEncounterTier eff_tier, const ScalingConfig* config) noexcept {
    if (value <= 0 || base_level <= 0 || effective_level <= 0 || effective_level == base_level) {
        return 1.0;
    }
    const ScalingConfig& cfg = ResolveConfig(config);
    double level_mult = EvalLevelRatio(effective_level, base_level, cfg.StatExponent(kind, eff_tier), &cfg);
    if (effective_level > base_level) {
        const double ref_base = EvalEnemyReferenceStat(kind, base_level, &cfg);
        const double ref_eff = EvalEnemyReferenceStat(kind, effective_level, &cfg);
        if (ref_base > 0.0 && ref_eff > ref_base) {
            const double archetype = std::clamp(static_cast<double>(value) / ref_base,
                                                cfg.enemy_reference.archetype_min, cfg.enemy_reference.archetype_max);
            double baseline_mult = (archetype * ref_eff) / static_cast<double>(value);
            if (IsBossEncounterTier(eff_tier)) {
                const double norm_ratio = EvalLevelRatio(effective_level, base_level,
                                                         cfg.StatExponent(kind, EnemyEncounterTier::Normal), &cfg);
                if (norm_ratio > 0.0) {
                    baseline_mult *= (level_mult / norm_ratio);
                }
            }
            level_mult = std::max(level_mult, baseline_mult);
        }
    }
    return level_mult;
}

ScalingPlan ScalingSystem::BuildEnemyStatPlan(const EnemyStatScaleRequest& req) noexcept {
    const core::i64 stat_cap = EnemyStatCap(req.kind);
    ScalingPlan plan{
        .base_value = req.value,
        .outcome = OutcomeKind::Stat,
        .is_party = false,
        .enemy_stats_scaled = false,
        .min_floor = req.value == 0 ? 0 : 1,
        .max_ceiling = req.at_sentinel ? std::max(stat_cap, req.value) : stat_cap,
    };
    if (req.at_sentinel || req.value <= 0 || req.tier == EnemyEncounterTier::ScriptedEvent) {
        return plan;
    }
    const ScalingConfig& cfg = ResolveConfig(req.config);
    const EnemyScalingOverride ovr = req.enemy_override.active
                                         ? req.enemy_override
                                         : ResolveEnemyScalingOverride(req.enemy_type, req.encounter_id, req.family);
    bool skip_level = false;
    const EnemyEncounterTier eff_tier =
        EffectiveEnemyTierForScaling(req.tier, req.is_boss, req.boss_scaling_mode, skip_level);
    const bool is_boss = IsBossScaledTarget(req.is_boss, eff_tier, req.tier);
    const bool level_changed = HasLevelChanged(skip_level, req.base_level, req.effective_level);
    if (!level_changed && req.world_tier == kWorldTierNeutral && req.curve == ScaleCurve::Off && !ovr.active) {
        return plan;
    }
    const ScaleCurveProfile& profile = cfg.Curve(req.curve);
    double base_mult = EnemyCurveStatMult(profile, req.kind);
    if (level_changed) {
        base_mult *= EvalEnemyStatLevelMult(req.value, req.kind, req.base_level, req.effective_level, eff_tier, &cfg);
    }
    if (req.world_tier != kWorldTierNeutral) {
        base_mult *= WorldTierEnemyMult(req.world_tier, req.party_avg_level, req.effective_level, req.max_level,
                                        is_boss, req.boss_scaling_mode, req.kind, cfg);
    }
    if (ovr.active) {
        base_mult *= ovr.StatMult(req.kind);
    }
    plan = base_mult != 1.0 ? plan.WithBaseTier(base_mult) : plan;
    double total_mult = base_mult;
    if (WantsBossPressure(is_boss, level_changed, req.world_tier, req.curve, req.kind)) {
        const double pressure = profile.boss_pressure_mult;
        if (pressure > 1.0) {
            plan = plan.WithBossPressure(pressure);
            total_mult *= pressure;
        }
    }
    if (req.value > 0 && total_mult >= cfg.combat.tiny_stat_bump_threshold && plan.max_ceiling > req.value) {
        plan.min_floor = std::max(plan.min_floor, std::min(plan.max_ceiling, req.value + 1));
    }
    return plan;
}

} // namespace sim::scaling
