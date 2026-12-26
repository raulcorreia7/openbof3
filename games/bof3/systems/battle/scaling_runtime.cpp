#include <bof3/systems/battle/scaling_runtime.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace bof3::battle {

::core::Expected<ScalingRuntimeState, ::core::Str> LoadScalingConfigFromText(::core::StrView toml_text,
                                                                             bool vanilla_caps) {
    sim::scaling::ParsedScalingBundle bundle{};
    std::string err;
    if (!sim::scaling::ParseScalingConfigTOML(toml_text, sim::scaling::DefaultScalingConfig(), bundle, &err)) {
        return std::unexpected(::core::Str{err.empty() ? "invalid scaling TOML" : err});
    }
    ScalingRuntimeState state{};
    state.config = bundle.config;
    state.loaded_from_vfs = true;
    state.vanilla_caps = vanilla_caps;
    return state;
}

::core::i64 EvaluateScaledEnemyStat(const ScalingRuntimeState& state, sim::scaling::EnemyStatKind kind,
                                    ::core::i64 base_value, ::core::i32 base_level, ::core::i32 effective_level,
                                    ::core::i32 world_tier, sim::scaling::ScaleCurve curve, bool is_boss) noexcept {
    if (base_value <= 0) return base_value;

    if (state.vanilla_caps) {
        sim::scaling::EnemyStatScaleRequest req{};
        req.value = base_value;
        req.kind = kind;
        req.base_level = base_level;
        req.effective_level = effective_level;
        req.world_tier = world_tier;
        req.curve = curve;
        req.is_boss = is_boss;
        req.tier = is_boss ? sim::scaling::EnemyEncounterTier::MajorBoss : sim::scaling::EnemyEncounterTier::Normal;
        req.config = &state.config;
        return sim::scaling::ScaleEnemyStat(req);
    }

    // Uncapped 64-bit evaluation: apply level-ratio multiplier, world tier multiplier, and curve multiplier
    // without clamping to 16-bit retail ceilings.
    const sim::scaling::EnemyEncounterTier eff_tier =
        is_boss ? sim::scaling::EnemyEncounterTier::MajorBoss : sim::scaling::EnemyEncounterTier::Normal;
    const ::core::f64 lvl_mult =
        sim::scaling::EvalEnemyStatLevelMult(base_value, kind, base_level, effective_level, eff_tier, &state.config);
    const sim::scaling::WorldTierProfile wt = sim::scaling::EvalWorldTierProfile(
        world_tier, std::max(1, effective_level), sim::scaling::kMaxLevelUnlocked, &state.config);

    ::core::f64 wt_mult = wt.core_mult;
    if (kind == sim::scaling::EnemyStatKind::Hp) {
        wt_mult = wt.hp_mult;
    } else if (kind == sim::scaling::EnemyStatKind::Ap) {
        wt_mult = wt.ap_mult;
    } else if (kind == sim::scaling::EnemyStatKind::Defense) {
        wt_mult = wt.def_mult;
    } else if (kind == sim::scaling::EnemyStatKind::Agility) {
        wt_mult = wt.agi_mult;
    }

    const ::core::f64 curve_mult = state.config.Curve(curve).enemy_stat_mult;
    const ::core::f64 scaled = static_cast<::core::f64>(base_value) * lvl_mult * wt_mult * curve_mult;
    if (!std::isfinite(scaled) || scaled <= 1.0) return 1;
    const ::core::f64 max_i64 = static_cast<::core::f64>(std::numeric_limits<::core::i64>::max() / 2);
    return static_cast<::core::i64>(std::llround(std::min(scaled, max_i64)));
}

::core::i64 EvaluateScaledTurnRegen(const ScalingRuntimeState& state, ::core::i64 max_pool,
                                    sim::scaling::TurnRegenRequest req) noexcept {
    if (req.config == nullptr) {
        req.config = &state.config;
    }
    return sim::scaling::EvalTurnRegenPerRound(max_pool, req);
}

} // namespace bof3::battle
