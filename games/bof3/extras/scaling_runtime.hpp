#pragma once

// Opt-in runtime bridge connecting engine sim::scaling (TOML config, DT 0..20, anti-sponge regen)
// to BOF3 combat/encounter formulas with optional uncapped i64 evaluation vs vanilla caps.

#include <bof3/assets/schema/content.hpp>
#include <bof3/extras/enhanced_settings.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/scaling/config.hpp>
#include <engine/sim/scaling/director.hpp>
#include <engine/sim/scaling/formulas.hpp>

#include <vector>

namespace bof3::extras {

struct ScalingRuntimeState {
    sim::scaling::ScalingConfig config = sim::scaling::DefaultScalingConfig();
    sim::scaling::ScaleCurve active_curve = sim::scaling::ScaleCurve::Off;
    ::core::i32 dragon_tier = 0;
    bool adaptive_director = false;
    bool loaded_from_vfs = false;
    bool vanilla_caps = false;

    [[nodiscard]] constexpr bool IsActive() const noexcept {
        return active_curve != sim::scaling::ScaleCurve::Off || dragon_tier > 0;
    }
};

enum class GameplayPresetId : ::core::u8 {
    Off = 0,
    Balanced = 1,
    Dynamic = 2,
    Challenge = 3,
    Overdrive = 4,
    Custom = 5,
};

void ApplyGameplayPreset(EnhancedSettings& settings, sim::scaling::ScalingConfig& config,
                         GameplayPresetId preset) noexcept;

[[nodiscard]] GameplayPresetId DetectGameplayPreset(const EnhancedSettings& settings,
                                                    const sim::scaling::ScalingConfig& config) noexcept;

void ApplyGameplayPreset(EnhancedSettings& settings, ScalingRuntimeState& state, GameplayPresetId preset) noexcept;

[[nodiscard]] GameplayPresetId DetectGameplayPreset(const EnhancedSettings& settings,
                                                    const ScalingRuntimeState& state) noexcept;

// Pure POD enemy stat block so bof3_extras has zero dependency on bof3_systems.
struct ScaledEnemyStats {
    ::core::i64 level = 1;
    ::core::i64 max_hp = 1;
    ::core::i64 max_ap = 0;
    ::core::i64 power = 1;
    ::core::i64 defense = 0;
    ::core::i64 agility = 1;
    ::core::i64 intelligence = 0;
};

// Single-shout / single-show crit latch for multi-target AoE actions.
struct AoeCritPresentationLatch {
    bool crit_presented = false;

    [[nodiscard]] constexpr bool Consume(bool is_crit) noexcept {
        if (!is_crit || crit_presented) return false;
        crit_presented = true;
        return true;
    }

    constexpr void Reset() noexcept { crit_presented = false; }
};

[[nodiscard]] ::core::Expected<ScalingRuntimeState, ::core::Str> LoadScalingConfigFromText(::core::StrView toml_text,
                                                                                           bool vanilla_caps = false);

[[nodiscard]] ::core::i32 ResolveEffectiveEnemyLevel(const ScalingRuntimeState& state, ::core::i32 base_level,
                                                     ::core::i32 party_avg_level) noexcept;

[[nodiscard]] ::core::i64 EvaluateScaledEnemyStat(const ScalingRuntimeState& state, sim::scaling::EnemyStatKind kind,
                                                  ::core::i64 base_value, ::core::i32 base_level,
                                                  ::core::i32 effective_level, ::core::i32 world_tier,
                                                  sim::scaling::ScaleCurve curve, bool is_boss = false) noexcept;

void ScaleEnemyStatBlock(const ScalingRuntimeState& state, const Enemy& def, ::core::i32 party_avg_level, bool is_boss,
                         ScaledEnemyStats& stats) noexcept;

[[nodiscard]] std::vector<Enemy> RollDynamicEncounterPack(const ScalingRuntimeState& state, const FieldMap& area,
                                                          ::core::Span<const Enemy> base_foes,
                                                          ::core::i32 party_avg_level, ::core::u64 battle_seed);

[[nodiscard]] ::core::i64 ScaleBattleAbilityDamage(const ScalingRuntimeState& state,
                                                   sim::scaling::AbilityScaleRequest req) noexcept;

[[nodiscard]] ::core::i64 ScaleBattleHealAmount(const ScalingRuntimeState& state,
                                                sim::scaling::HealScaleRequest req) noexcept;

[[nodiscard]] ::core::i64 ScaleBattleItemEffect(const ScalingRuntimeState& state,
                                                sim::scaling::ItemScaleRequest req) noexcept;

[[nodiscard]] ::core::i32 EvaluateUnifiedPhysicalCritPct(const ScalingRuntimeState& state, ::core::i64 raw_chance,
                                                         ::core::i64 atk_agi, ::core::i64 def_agi, bool is_party,
                                                         ::core::i32 party_avg_level,
                                                         ::core::i32 rng_bonus_pct = 0) noexcept;

[[nodiscard]] ::core::i32 EvaluateUnifiedSpellCritPct(const ScalingRuntimeState& state, ::core::i64 caster_int,
                                                      ::core::i64 target_int, ::core::i32 caster_phys_crit,
                                                      bool is_party, ::core::i32 rng_bonus_pct = 0) noexcept;

[[nodiscard]] ::core::i64 ApplySpellCritDamageScaled(const ScalingRuntimeState& state, ::core::i64 damage) noexcept;

[[nodiscard]] ::core::i64 EvaluateScaledTurnRegen(const ScalingRuntimeState& state, ::core::i64 max_pool,
                                                  sim::scaling::TurnRegenRequest req) noexcept;

[[nodiscard]] sim::scaling::DragonApResolution ResolveDragonApUpkeep(sim::scaling::DragonApTurnState& turn_state,
                                                                     ::core::i32 current_round, ::core::i64 cur_ap,
                                                                     ::core::i64 base_upkeep, ::core::i64 ap_delta,
                                                                     ::core::i32 dragon_ap_percent = 100) noexcept;

void NotifyDragonFormReverted(sim::scaling::DragonApTurnState& turn_state, ::core::i32 current_round) noexcept;

[[nodiscard]] sim::scaling::DragonApRegenConsumeResult
ConsumeDragonApRegenHook(sim::scaling::DragonApTurnState& turn_state, ::core::i32 current_round, bool mid_revert,
                         ::core::i64 base_value) noexcept;

[[nodiscard]] constexpr bool IsDragonFormRevertedThisRound(const sim::scaling::DragonApTurnState& turn_state,
                                                           ::core::i32 current_round) noexcept {
    return turn_state.round == current_round && turn_state.phase == sim::scaling::DragonApTurnPhase::FormReverted;
}

[[nodiscard]] ::core::i64 ScaleBattleReward(const ScalingRuntimeState& state, sim::scaling::RewardKind kind,
                                            ::core::i64 base_value, ::core::i32 base_level, ::core::i32 effective_level,
                                            ::core::i32 party_avg_level, bool is_boss) noexcept;

[[nodiscard]] std::vector<Enemy> BuildScaledRewardDefs(const ScalingRuntimeState& state,
                                                       ::core::Span<const Enemy> enemy_defs,
                                                       ::core::i32 party_avg_level, bool encounter_is_boss,
                                                       ::core::i32 exp_mult_pct = 100,
                                                       ::core::i32 currency_mult_pct = 100);

} // namespace bof3::extras
