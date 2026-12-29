#include <bof3/extras/scaling_runtime.hpp>
#include <engine/sim/scaling/plan.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>

namespace bof3::extras {
namespace {

constexpr ::core::i32 kDefaultCritAgiScaling = 100;
constexpr ::core::i32 kDefaultBaseSpellCritPct = 5;
constexpr ::core::u64 kSplitMixStep = 0x9E3779B97F4A7C15ULL;
constexpr ::core::u64 kSplitMixMul1 = 0xBF58476D1CE4E5B9ULL;
constexpr ::core::u64 kSplitMixMul2 = 0x94D049BB133111EBULL;
constexpr ::core::u32 kSplitMixShift1 = 30u;
constexpr ::core::u32 kSplitMixShift2 = 27u;
constexpr ::core::u32 kSplitMixShift3 = 31u;
constexpr ::core::usize kClassicMaxPackSize = 8u;
constexpr ::core::u8 kSpawnChanceDenom = 16u;
constexpr ::core::i64 kClassicDamageCap = 9999;
constexpr ::core::u64 kPackRngSalt = 0xA5A55A5AF00DFACEULL;
constexpr ::core::i64 kRewardCeilingDiv = 4;
constexpr ::core::i32 kNeutralMultPct = 100;
constexpr ::core::f64 kMaxSafeI64AsDouble = 4611686018427387903.0;

[[nodiscard]] ::core::u64 NextSplitMix64(::core::u64& state) noexcept {
    state += kSplitMixStep;
    ::core::u64 z = state;
    z = (z ^ (z >> kSplitMixShift1)) * kSplitMixMul1;
    z = (z ^ (z >> kSplitMixShift2)) * kSplitMixMul2;
    return z ^ (z >> kSplitMixShift3);
}

struct GameplayPresetSpec {
    GameplayPresetId id = GameplayPresetId::Off;
    ::core::i32 exp_mult_pct = kNeutralMultPct;
    ::core::i32 currency_mult_pct = kNeutralMultPct;
    ::core::i32 bench_exp_pct = 0;
    ::core::i32 ap_cost_pct = kNeutralMultPct;
    ::core::i32 world_tier = 0;
    sim::scaling::ScaleCurve curve = sim::scaling::ScaleCurve::Off;
    bool adaptive_director = false;
};

constexpr ::core::usize kGameplayPresetSpecCount = 5u;

constexpr std::array<GameplayPresetSpec, kGameplayPresetSpecCount> kGameplayPresetSpecs{{
    {
        .id = GameplayPresetId::Off,
        .exp_mult_pct = 100,
        .currency_mult_pct = 100,
        .bench_exp_pct = 0,
        .ap_cost_pct = 100,
        .world_tier = 0,
        .curve = sim::scaling::ScaleCurve::Off,
        .adaptive_director = false,
    },
    {
        .id = GameplayPresetId::Balanced,
        .exp_mult_pct = 125,
        .currency_mult_pct = 200,
        .bench_exp_pct = 25,
        .ap_cost_pct = 100,
        .world_tier = 0,
        .curve = sim::scaling::ScaleCurve::Balanced,
        .adaptive_director = false,
    },
    {
        .id = GameplayPresetId::Dynamic,
        .exp_mult_pct = 125,
        .currency_mult_pct = 200,
        .bench_exp_pct = 25,
        .ap_cost_pct = 100,
        .world_tier = 2,
        .curve = sim::scaling::ScaleCurve::Dynamic,
        .adaptive_director = true,
    },
    {
        .id = GameplayPresetId::Challenge,
        .exp_mult_pct = 100,
        .currency_mult_pct = 100,
        .bench_exp_pct = 0,
        .ap_cost_pct = 125,
        .world_tier = 5,
        .curve = sim::scaling::ScaleCurve::Challenge,
        .adaptive_director = false,
    },
    {
        .id = GameplayPresetId::Overdrive,
        .exp_mult_pct = 150,
        .currency_mult_pct = 300,
        .bench_exp_pct = 50,
        .ap_cost_pct = 75,
        .world_tier = 4,
        .curve = sim::scaling::ScaleCurve::Overdrive,
        .adaptive_director = false,
    },
}};

[[nodiscard]] const GameplayPresetSpec* FindGameplayPresetSpec(GameplayPresetId preset) noexcept {
    for (const GameplayPresetSpec& spec : kGameplayPresetSpecs) {
        if (spec.id == preset) {
            return &spec;
        }
    }
    return nullptr;
}

[[nodiscard]] bool MatchesGameplayPresetSpec(const EnhancedSettings& settings,
                                             const GameplayPresetSpec& spec) noexcept {
    return settings.exp_mult_pct == spec.exp_mult_pct && settings.currency_mult_pct == spec.currency_mult_pct &&
           settings.bench_exp_pct == spec.bench_exp_pct && settings.ap_cost_pct == spec.ap_cost_pct &&
           settings.world_tier == spec.world_tier && settings.scale_curve == static_cast<::core::u8>(spec.curve) &&
           settings.adaptive_director == spec.adaptive_director;
}

} // namespace

void ApplyGameplayPreset(EnhancedSettings& settings, sim::scaling::ScalingConfig& config,
                         GameplayPresetId preset) noexcept {
    const GameplayPresetSpec* spec = FindGameplayPresetSpec(preset);
    if (spec == nullptr) {
        return;
    }
    config = sim::scaling::DefaultScalingConfig();
    settings.exp_mult_pct = spec->exp_mult_pct;
    settings.currency_mult_pct = spec->currency_mult_pct;
    settings.bench_exp_pct = spec->bench_exp_pct;
    settings.ap_cost_pct = spec->ap_cost_pct;
    settings.world_tier = spec->world_tier;
    settings.scale_curve = static_cast<::core::u8>(spec->curve);
    settings.adaptive_director = spec->adaptive_director;
    settings.Clamp();
}

GameplayPresetId DetectGameplayPreset(const EnhancedSettings& settings,
                                      const sim::scaling::ScalingConfig& config) noexcept {
    if (config != sim::scaling::DefaultScalingConfig()) {
        return GameplayPresetId::Custom;
    }
    for (const GameplayPresetSpec& spec : kGameplayPresetSpecs) {
        if (MatchesGameplayPresetSpec(settings, spec)) {
            return spec.id;
        }
    }
    return GameplayPresetId::Custom;
}

void ApplyGameplayPreset(EnhancedSettings& settings, ScalingRuntimeState& state, GameplayPresetId preset) noexcept {
    if (preset == GameplayPresetId::Custom) {
        return;
    }
    ApplyGameplayPreset(settings, state.config, preset);
    state.dragon_tier = settings.world_tier;
    state.active_curve = static_cast<sim::scaling::ScaleCurve>(settings.scale_curve);
    state.adaptive_director = settings.adaptive_director;
}

GameplayPresetId DetectGameplayPreset(const EnhancedSettings& settings, const ScalingRuntimeState& state) noexcept {
    if (state.dragon_tier != settings.world_tier ||
        static_cast<::core::u8>(state.active_curve) != settings.scale_curve ||
        state.adaptive_director != settings.adaptive_director) {
        return GameplayPresetId::Custom;
    }
    return DetectGameplayPreset(settings, state.config);
}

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

::core::i32 ResolveEffectiveEnemyLevel(const ScalingRuntimeState& state, ::core::i32 base_level,
                                       ::core::i32 party_avg_level) noexcept {
    const ::core::i32 clamped_base = std::max<::core::i32>(1, base_level);
    if (!state.IsActive()) return clamped_base;
    const ::core::i32 max_lvl =
        state.vanilla_caps ? sim::scaling::kMaxLevelClassic
                           : static_cast<::core::i32>(std::min<::core::i64>(sim::scaling::kMaxLevelUnlocked,
                                                                            std::numeric_limits<::core::i32>::max()));
    const ::core::i32 target = sim::scaling::EvalDragonTrialTargetLevel(
        clamped_base, std::max<::core::i32>(1, party_avg_level), state.dragon_tier);
    return std::clamp<::core::i32>(target, clamped_base, max_lvl);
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

    const sim::scaling::EnemyEncounterTier eff_tier =
        is_boss ? sim::scaling::EnemyEncounterTier::MajorBoss : sim::scaling::EnemyEncounterTier::Normal;
    const ::core::f64 lvl_mult =
        sim::scaling::EvalEnemyStatLevelMult(base_value, kind, base_level, effective_level, eff_tier, &state.config);
    const sim::scaling::WorldTierProfile wt = sim::scaling::EvalWorldTierProfile(
        world_tier, std::max(1, effective_level),
        static_cast<int>(std::min<::core::i64>(sim::scaling::kMaxLevelUnlocked, std::numeric_limits<int>::max())),
        &state.config);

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
    return static_cast<::core::i64>(std::llround(std::min(scaled, kMaxSafeI64AsDouble)));
}

void ScaleEnemyStatBlock(const ScalingRuntimeState& state, const Enemy& def, ::core::i32 party_avg_level, bool is_boss,
                         ScaledEnemyStats& stats) noexcept {
    if (!state.IsActive()) return;
    const ::core::i32 base_lvl = static_cast<::core::i32>(std::max<::core::u32>(1u, def.level));
    const ::core::i32 eff_lvl = ResolveEffectiveEnemyLevel(state, base_lvl, party_avg_level);
    const auto scale_one = [&](sim::scaling::EnemyStatKind kind, ::core::i64 val) noexcept {
        return EvaluateScaledEnemyStat(state, kind, val, base_lvl, eff_lvl, state.dragon_tier, state.active_curve,
                                       is_boss);
    };
    stats.level = eff_lvl;
    stats.max_hp = std::max<::core::i64>(1, scale_one(sim::scaling::EnemyStatKind::Hp, stats.max_hp));
    if (stats.max_ap > 0) {
        stats.max_ap = std::max<::core::i64>(1, scale_one(sim::scaling::EnemyStatKind::Ap, stats.max_ap));
    }
    stats.power = std::max<::core::i64>(1, scale_one(sim::scaling::EnemyStatKind::Power, stats.power));
    stats.defense = std::max<::core::i64>(0, scale_one(sim::scaling::EnemyStatKind::Defense, stats.defense));
    stats.agility = std::max<::core::i64>(1, scale_one(sim::scaling::EnemyStatKind::Agility, stats.agility));
    stats.intelligence =
        std::max<::core::i64>(0, scale_one(sim::scaling::EnemyStatKind::Intelligence, stats.intelligence));
}

std::vector<Enemy> RollDynamicEncounterPack(const ScalingRuntimeState& state, const FieldMap& area,
                                            ::core::Span<const Enemy> base_foes, ::core::i32 party_avg_level,
                                            ::core::u64 battle_seed) {
    std::vector<Enemy> pack(base_foes.begin(), base_foes.end());
    if (!state.IsActive() || state.dragon_tier <= 0 || area.units.empty()) return pack;

    const auto chances = sim::scaling::ComputeEncounterSpawnChances(
        sim::scaling::kAreaScalingOff, 0, 0, std::max<::core::i32>(1, party_avg_level), state.dragon_tier,
        sim::scaling::kEnemyPackAdaptive);
    const ::core::i32 extra =
        sim::scaling::RollDynamicReinforcementCount(state.dragon_tier, sim::scaling::kEnemyPackAdaptive, battle_seed);
    if (extra <= 0) return pack;

    ::core::u64 rng_state = battle_seed ^ kPackRngSalt;
    for (::core::i32 i = 0; i < extra; ++i) {
        if (state.vanilla_caps && pack.size() >= kClassicMaxPackSize) break;
        const ::core::usize slot = std::min<::core::usize>(pack.size(), chances.size() - 1u);
        const ::core::u64 roll = NextSplitMix64(rng_state);
        if (static_cast<::core::u8>(roll % kSpawnChanceDenom) >= chances[slot]) continue;
        const auto pick = static_cast<::core::usize>(NextSplitMix64(rng_state) % area.units.size());
        pack.push_back(area.units[pick]);
    }
    return pack;
}

namespace {

template <class Req, class BuildPlanFn>
[[nodiscard]] ::core::i64 ResolveScaledBattleValue(const ScalingRuntimeState& state, Req req,
                                                   BuildPlanFn&& build_plan) noexcept {
    req.curve = state.active_curve;
    req.world_tier = state.dragon_tier;
    req.max_level =
        state.vanilla_caps
            ? sim::scaling::kMaxLevelClassic
            : static_cast<int>(std::min<::core::i64>(sim::scaling::kMaxLevelUnlocked, std::numeric_limits<int>::max()));
    req.cap = state.vanilla_caps ? kClassicDamageCap : sim::scaling::kDamageCapUncapped;
    req.config = &state.config;
    return sim::scaling::ScalingSystem::ResolveOnce(build_plan(req));
}

} // namespace

::core::i64 ScaleBattleAbilityDamage(const ScalingRuntimeState& state, sim::scaling::AbilityScaleRequest req) noexcept {
    if (!state.IsActive() || req.value <= 0) return req.value;
    return ResolveScaledBattleValue(state, req, [](const sim::scaling::AbilityScaleRequest& r) noexcept {
        return sim::scaling::ScalingSystem::BuildAbilityPlan(r);
    });
}

::core::i64 ScaleBattleHealAmount(const ScalingRuntimeState& state, sim::scaling::HealScaleRequest req) noexcept {
    if (!state.IsActive() || req.value == 0) return req.value;
    return ResolveScaledBattleValue(state, req, [](const sim::scaling::HealScaleRequest& r) noexcept {
        return sim::scaling::ScalingSystem::BuildHealPlan(r);
    });
}

::core::i64 ScaleBattleItemEffect(const ScalingRuntimeState& state, sim::scaling::ItemScaleRequest req) noexcept {
    if (!state.IsActive() || req.value <= 0) return req.value;
    return ResolveScaledBattleValue(state, req, [](const sim::scaling::ItemScaleRequest& r) noexcept {
        return sim::scaling::ScalingSystem::BuildItemPlan(r);
    });
}

::core::i32 EvaluateUnifiedPhysicalCritPct(const ScalingRuntimeState& state, ::core::i64 raw_chance,
                                           ::core::i64 atk_agi, ::core::i64 def_agi, bool is_party,
                                           ::core::i32 party_avg_level, ::core::i32 rng_bonus_pct) noexcept {
    sim::scaling::PhysicalCritRequest req{};
    req.raw_chance = raw_chance;
    req.atk_agi = atk_agi;
    req.def_agi = def_agi;
    req.crit_agi_scaling = kDefaultCritAgiScaling;
    req.is_party = is_party;
    req.curve = state.active_curve;
    req.world_tier = state.dragon_tier;
    req.rng_bonus_pct = rng_bonus_pct;
    req.party_avg_level = std::max<::core::i32>(1, party_avg_level);
    req.max_level =
        state.vanilla_caps
            ? sim::scaling::kMaxLevelClassic
            : static_cast<int>(std::min<::core::i64>(sim::scaling::kMaxLevelUnlocked, std::numeric_limits<int>::max()));
    req.config = &state.config;
    return sim::scaling::EvalPhysicalCritChancePct(req);
}

::core::i32 EvaluateUnifiedSpellCritPct(const ScalingRuntimeState& state, ::core::i64 caster_int,
                                        ::core::i64 target_int, ::core::i32 caster_phys_crit, bool is_party,
                                        ::core::i32 rng_bonus_pct) noexcept {
    if (!is_party && state.dragon_tier <= 0) return 0;
    sim::scaling::SpellCritRequest req{};
    req.base_pct = kDefaultBaseSpellCritPct;
    req.caster_int = caster_int;
    req.target_int = target_int;
    req.caster_phys_crit = caster_phys_crit;
    req.is_party = is_party;
    req.curve = state.active_curve;
    req.rng_bonus_pct = rng_bonus_pct;
    req.config = &state.config;
    return sim::scaling::EvalSpellCritChancePct(req);
}

::core::i64 ApplySpellCritDamageScaled(const ScalingRuntimeState& state, ::core::i64 damage) noexcept {
    const ::core::i64 cap = state.vanilla_caps ? kClassicDamageCap : sim::scaling::kDamageCapUncapped;
    const ::core::i64 crit_dmg_pct = state.config.Curve(state.active_curve).spell_crit_dmg_pct;
    return sim::scaling::ApplySpellCritDamage(damage, cap, crit_dmg_pct);
}

::core::i64 EvaluateScaledTurnRegen(const ScalingRuntimeState& state, ::core::i64 max_pool,
                                    sim::scaling::TurnRegenRequest req) noexcept {
    if (req.config == nullptr) {
        req.config = &state.config;
    }
    return sim::scaling::EvalTurnRegenPerRound(max_pool, req);
}

sim::scaling::DragonApResolution ResolveDragonApUpkeep(sim::scaling::DragonApTurnState& turn_state,
                                                       ::core::i32 current_round, ::core::i64 cur_ap,
                                                       ::core::i64 base_upkeep, ::core::i64 ap_delta,
                                                       ::core::i32 dragon_ap_percent) noexcept {
    const ::core::i32 clamped_pct =
        std::clamp<::core::i32>(dragon_ap_percent, sim::scaling::kApCostPercentMin, sim::scaling::kApCostPercentMax);
    const ::core::i64 scaled_upkeep =
        base_upkeep > 0 ? (base_upkeep * static_cast<::core::i64>(clamped_pct)) / kNeutralMultPct : 0;
    return turn_state.ResolveUpkeep(current_round, cur_ap, scaled_upkeep, ap_delta);
}

void NotifyDragonFormReverted(sim::scaling::DragonApTurnState& turn_state, ::core::i32 current_round) noexcept {
    turn_state.OnReverted(current_round);
}

sim::scaling::DragonApRegenConsumeResult ConsumeDragonApRegenHook(sim::scaling::DragonApTurnState& turn_state,
                                                                  ::core::i32 current_round, bool mid_revert,
                                                                  ::core::i64 base_value) noexcept {
    return turn_state.ConsumeRegenHook(current_round, mid_revert, base_value);
}

::core::i64 ScaleBattleReward(const ScalingRuntimeState& state, sim::scaling::RewardKind kind, ::core::i64 base_value,
                              ::core::i32 base_level, ::core::i32 effective_level, ::core::i32 party_avg_level,
                              bool is_boss) noexcept {
    if (!state.IsActive() || base_value <= 0) return base_value;
    sim::scaling::RewardScaleRequest req{};
    req.kind = kind;
    req.value = base_value;
    req.base_level = std::max<::core::i32>(1, base_level);
    req.effective_level = std::max<::core::i32>(req.base_level, effective_level);
    req.world_tier = state.dragon_tier;
    req.curve = state.active_curve;
    req.is_boss = is_boss;
    req.tier = is_boss ? sim::scaling::EnemyEncounterTier::MajorBoss : sim::scaling::EnemyEncounterTier::Normal;
    req.party_avg_level = std::max<::core::i32>(1, party_avg_level);
    req.max_level =
        state.vanilla_caps
            ? sim::scaling::kMaxLevelClassic
            : static_cast<int>(std::min<::core::i64>(sim::scaling::kMaxLevelUnlocked, std::numeric_limits<int>::max()));
    req.ceiling = state.vanilla_caps ? sim::scaling::kSafeRewardCeiling
                                     : std::numeric_limits<::core::i64>::max() / kRewardCeilingDiv;
    req.config = &state.config;
    return sim::scaling::ScalingSystem::ResolveOnce(sim::scaling::ScalingSystem::BuildRewardPlan(req));
}

std::vector<Enemy> BuildScaledRewardDefs(const ScalingRuntimeState& state, ::core::Span<const Enemy> enemy_defs,
                                         ::core::i32 party_avg_level, bool encounter_is_boss, ::core::i32 exp_mult_pct,
                                         ::core::i32 currency_mult_pct) {
    constexpr ::core::i64 kPct = 100;
    std::vector<Enemy> scaled(enemy_defs.begin(), enemy_defs.end());
    for (Enemy& def : scaled) {
        ::core::i64 xp = def.xp;
        ::core::i64 money = def.money;
        if (state.IsActive()) {
            const ::core::i32 blvl = static_cast<::core::i32>(std::max<::core::u32>(1u, def.level));
            const ::core::i32 elvl = ResolveEffectiveEnemyLevel(state, blvl, party_avg_level);
            const bool is_b = encounter_is_boss || def.boss;
            xp = ScaleBattleReward(state, sim::scaling::RewardKind::EnemyExp, xp, blvl, elvl, party_avg_level, is_b);
            money = ScaleBattleReward(state, sim::scaling::RewardKind::EnemyCurrency, money, blvl, elvl,
                                      party_avg_level, is_b);
        }
        if (exp_mult_pct != kNeutralMultPct) xp = (xp * exp_mult_pct) / kPct;
        if (currency_mult_pct != kNeutralMultPct) money = (money * currency_mult_pct) / kPct;
        def.xp = static_cast<::core::i32>(std::clamp<::core::i64>(xp, 0, std::numeric_limits<::core::i32>::max()));
        def.money =
            static_cast<::core::i32>(std::clamp<::core::i64>(money, 0, std::numeric_limits<::core::i32>::max()));
    }
    return scaled;
}

} // namespace bof3::extras
