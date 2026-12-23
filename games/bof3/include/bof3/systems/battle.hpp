#pragma once

// Tag-based N-vs-M battle turn pipeline, multi-phase boss StateMachine,
// Diablo/PoE affixes with aura sockets, spells with FeedbackCue, and swappable rulesets.

#include <bof3/systems/battle_turn_regen.hpp>
#include <bof3/systems/enemy_encounter_tier.hpp>
#include <bof3/systems/stats.hpp>
#include <engine/base/containers/small_vector.hpp>
#include <engine/base/containers/state_machine.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>
#include <engine/sim/scaling_math.hpp>

#include <entt/entity/registry.hpp>
#include <memory>

namespace bof3::systems {

constexpr StrView kVanillaRulesetName = "vanilla";
constexpr StrView kModernRulesetName = "modern";
constexpr core::StrID kAffixOnHitHookId{"on_hit"};
constexpr core::StrID kBossDefeatedEventId{"defeated"};
constexpr core::StrID kBossPhaseDefaultSourceId{"boss_phase"};

constexpr f64 kDefaultBossPhaseThresholdRatio = 0.5;
constexpr f32 kDefaultEmitterDurationSec = 0.5f;
constexpr u32 kDefaultEmitterBurstCount = 32u;
constexpr f32 kDefaultFeedbackDurationSec = 0.15f;
constexpr f64 kDefaultSpellPowerScale = 1.0;
constexpr f64 kDefaultSpellBasePower = 10.0;
constexpr f64 kDefaultSpellAccuracyPct = 95.0;
constexpr i32 kDefaultAffixTier = 1;
constexpr i32 kDefaultFavoredEdgePct = 10;
constexpr i64 kUnboundDamageCap = 0;
constexpr f64 kDefaultTurnDtSec = 1.0;
constexpr u64 kDefaultBattleRngSeed = 1u;
constexpr i64 kDefaultAttackAccuracyPct = 100;
constexpr usize kInlinePhaseCapacity = 4u;
constexpr usize kInlineActiveAffixCapacity = 8u;
constexpr usize kInlineTargetCapacity = 8u;
constexpr usize kInlineTurnHistoryCapacity = 16u;

// EnTT tag components for arbitrary N-vs-M combatant membership and turn state.
struct IsCurrentTurn {};
struct WaitingForInput {};
struct IsAlly {};
struct IsEnemy {};

struct IsBossPart {
    entt::entity core_boss = entt::null;
    bool blocks_core = false;
};

enum class BossPhase : u8 {
    Dormant = 0,
    PhaseOne,
    PhaseTwo,
    Enraged,
    Exposed,
    Defeated,
};

struct BossPhaseValidator {
    [[nodiscard]] constexpr bool operator()(BossPhase from, BossPhase to) const noexcept {
        if (from == to) return false;
        switch (from) {
        case BossPhase::Dormant:
            return to == BossPhase::PhaseOne;
        case BossPhase::PhaseOne:
            return to == BossPhase::PhaseTwo || to == BossPhase::Exposed || to == BossPhase::Defeated;
        case BossPhase::PhaseTwo:
            return to == BossPhase::Enraged || to == BossPhase::Exposed || to == BossPhase::Defeated;
        case BossPhase::Exposed:
            return to == BossPhase::PhaseTwo || to == BossPhase::Enraged || to == BossPhase::Defeated;
        case BossPhase::Enraged:
            return to == BossPhase::Defeated;
        case BossPhase::Defeated:
            return false;
        }
        return false;
    }
};

struct BossPhaseThreshold {
    BossPhase target_phase = BossPhase::PhaseTwo;
    f64 hp_ratio_below = kDefaultBossPhaseThresholdRatio;
    core::StrID on_enter_event{};
    core::SmallVector<StatModifier, kInlinePhaseCapacity> phase_modifiers;
};

struct BossPhaseGraph {
    core::StateMachine<BossPhase, BossPhaseValidator> machine{BossPhase::Dormant};
    core::SmallVector<BossPhaseThreshold, kInlinePhaseCapacity> thresholds;
};

struct BossPhaseChangedEvent {
    entt::entity boss = entt::null;
    BossPhase previous = BossPhase::Dormant;
    BossPhase current = BossPhase::PhaseOne;
    core::StrID on_enter_event{};
};

struct AuraSocket {
    core::StrID aura_id{};
    f64 radius = 0.0;
    bool affects_allies = true;
    bool affects_enemies = false;
    core::SmallVector<StatModifier, kInlinePhaseCapacity> aura_modifiers;
};

struct AffixPrototype {
    core::StrID id{};
    Str name;
    core::SmallVector<StatModifier, kInlinePhaseCapacity> modifiers;
    Opt<AuraSocket> aura;
    core::StrID on_hit_event{};
    core::StrID on_turn_start_event{};
    i32 tier = kDefaultAffixTier;
};

struct ActiveAffixes {
    core::SmallVector<core::StrID, kInlineActiveAffixCapacity> affix_ids;
};

struct AffixTriggeredEvent {
    entt::entity source = entt::null;
    entt::entity target = entt::null;
    core::StrID affix_id{};
    core::StrID hook_event{};
    i64 magnitude = 0;
};

enum class TargetScope : u8 {
    SingleEnemy = 0,
    AllEnemies,
    SingleAlly,
    AllAllies,
    Self,
    AllCombatants,
};

struct ParticleEmitterDesc {
    core::StrID emitter_id{};
    f32 duration_sec = kDefaultEmitterDurationSec;
    u32 burst_count = kDefaultEmitterBurstCount;
    Vec3 tint{1.0f, 1.0f, 1.0f};
};

struct FeedbackCue {
    core::StrID sfx_id{};
    f32 rumble_low = 0.0f;
    f32 rumble_high = 0.0f;
    f32 shake_intensity = 0.0f;
    f32 duration_sec = kDefaultFeedbackDurationSec;
};

struct SpellPrototype {
    core::StrID id{};
    Str name;
    TargetScope targeting = TargetScope::SingleEnemy;
    i64 ap_cost = 0;
    f64 power_scale = kDefaultSpellPowerScale;
    f64 base_power = kDefaultSpellBasePower;
    f64 accuracy_pct = kDefaultSpellAccuracyPct;
    bool uses_intelligence = true;
    bool is_heal = false;
    ParticleEmitterDesc particles;
    FeedbackCue feedback;
};

struct SpellCastEvent {
    entt::entity caster = entt::null;
    core::StrID spell_id{};
    core::SmallVector<entt::entity, kInlineTargetCapacity> targets;
    i64 total_delta = 0;
    ParticleEmitterDesc particles;
    FeedbackCue feedback;
    bool is_crit = false;
    bool crit_cue_emitted = false;
};

enum class HitChanceMode : u8 {
    PhysicalOnEnemy = 0,
    EvadeOnParty = 1,
    Revive = 2,
    StatusOrAbility = 3,
    StatChangeDelta = 4,
};

struct HitChanceRequest {
    i64 raw_accuracy = 0;
    i64 atk_agi = 0;
    i64 def_agi = 0;
    i64 atk_level = 0;
    i64 def_level = 0;
    i64 def_evasion = 0;
    bool is_party_attacker = false;
    sim::RngMode rng_mode = sim::RngMode::Original;
    ScalingFormula formula = ScalingFormula::Balanced;
};

struct EvadeChanceRequest {
    i64 raw_evasion = 0;
    i64 atk_agi = 0;
    i64 def_agi = 0;
    i64 atk_accuracy = kDefaultAttackAccuracyPct;
    bool is_party_defender = false;
    sim::RngMode rng_mode = sim::RngMode::Original;
    bool overdrive_scaling = false;
    ScalingFormula formula = ScalingFormula::Balanced;
};

inline constexpr i64 kReviveClassicHitPct = 75;
inline constexpr i64 kStatusIntAnchor = 60;
inline constexpr f64 kStatusIntDeltaScale = 28.0;
inline constexpr i64 kStatusMinPct = 35;
inline constexpr i64 kStatusMaxPct = 95;
inline constexpr i64 kStatusModernBonusPct = 4;
inline constexpr i64 kStatusLuckyBonusPct = 7;
inline constexpr i64 kStatBuffMaxDelta = 50;
inline constexpr i64 kStatDebuffNormalMaxMag = 30;
inline constexpr i64 kStatDebuffBossMaxMag = 22;
inline constexpr f64 kBossDebuffBaseFactor = 0.70;

struct ReviveHitRequest {
    i64 raw_hit_pct = kReviveClassicHitPct;
    bool is_party_target = true;
    sim::RngMode rng_mode = sim::RngMode::Original;
    bool scaling_active = false;
    ScalingFormula formula = ScalingFormula::Balanced;
};

struct StatusHitRequest {
    i64 raw_hit_pct = kDefaultAttackAccuracyPct;
    i64 atk_int = 0;
    i64 def_int = 0;
    i64 resistance_pct = kDefaultAttackAccuracyPct;
    bool is_party_caster = false;
    bool same_side_helpful = false;
    sim::RngMode rng_mode = sim::RngMode::Original;
    ScalingFormula formula = ScalingFormula::Balanced;
};

struct StatChangeScaleRequest {
    i64 delta = 0;
    i64 atk_int = 0;
    i64 def_int = 0;
    bool is_party_caster = false;
    bool target_is_boss = false;
    bool overdrive_boost = false;
    ScalingFormula formula = ScalingFormula::Balanced;
    i32 dragon_trial = 0;
};

[[nodiscard]] i64 EvalTrueHitAboveHalf(i64 pct) noexcept;
[[nodiscard]] i64 EvalPhysicalHitChancePct(const HitChanceRequest& req) noexcept;
[[nodiscard]] i64 EvalPhysicalEvadeChancePct(const EvadeChanceRequest& req) noexcept;
[[nodiscard]] i64 EvalReviveHitChancePct(const ReviveHitRequest& req) noexcept;
[[nodiscard]] i64 EvalStatusAbilityHitChancePct(const StatusHitRequest& req) noexcept;
[[nodiscard]] i64 EvalStatChangeDelta(const StatChangeScaleRequest& req) noexcept;

class IBattleRules {
public:
    virtual ~IBattleRules() = default;

    [[nodiscard]] virtual StrView RulesetName() const noexcept = 0;
    [[nodiscard]] virtual i64 ComputeDamage(const ResolvedAttributes& attacker, const ResolvedAttributes& defender,
                                            const SpellPrototype* spell, bool is_ally_attacker,
                                            const Vitals& attacker_vitals, sim::DeterministicRng& rng) const = 0;
    [[nodiscard]] virtual bool CheckHit(f64 accuracy_pct, const ResolvedAttributes& defender, bool is_ally_attacker,
                                        sim::DeterministicRng& rng) const = 0;
    [[nodiscard]] virtual bool CheckHitWithAttacker(f64 accuracy_pct, const ResolvedAttributes& attacker,
                                                    const ResolvedAttributes& defender, bool is_ally_attacker,
                                                    sim::DeterministicRng& rng, bool overdrive_boost = false) const {
        (void)attacker;
        (void)overdrive_boost;
        return CheckHit(accuracy_pct, defender, is_ally_attacker, rng);
    }
    [[nodiscard]] virtual bool CheckEscape(const ResolvedAttributes& runner, i64 avg_enemy_agility, u32 attempts,
                                           sim::DeterministicRng& rng, sim::PityAccumulator& pity) const = 0;
    [[nodiscard]] virtual bool CheckExamineLearn(i32 base_denom, u32 attempts, sim::DeterministicRng& rng,
                                                 sim::PityAccumulator& pity) const = 0;
    [[nodiscard]] virtual bool LastWasCrit() const noexcept { return false; }
};

class VanillaRules final : public IBattleRules {
public:
    explicit VanillaRules(i64 optional_damage_cap = kUnboundDamageCap) noexcept : m_damage_cap(optional_damage_cap) {}

    [[nodiscard]] StrView RulesetName() const noexcept override { return kVanillaRulesetName; }
    [[nodiscard]] i64 ComputeDamage(const ResolvedAttributes& attacker, const ResolvedAttributes& defender,
                                    const SpellPrototype* spell, bool is_ally_attacker, const Vitals& attacker_vitals,
                                    sim::DeterministicRng& rng) const override;
    [[nodiscard]] bool CheckHit(f64 accuracy_pct, const ResolvedAttributes& defender, bool is_ally_attacker,
                                sim::DeterministicRng& rng) const override;
    [[nodiscard]] bool CheckEscape(const ResolvedAttributes& runner, i64 avg_enemy_agility, u32 attempts,
                                   sim::DeterministicRng& rng, sim::PityAccumulator& pity) const override;
    [[nodiscard]] bool CheckExamineLearn(i32 base_denom, u32 attempts, sim::DeterministicRng& rng,
                                         sim::PityAccumulator& pity) const override;

private:
    i64 m_damage_cap = kUnboundDamageCap;
};

class ModernRules final : public IBattleRules {
public:
    explicit ModernRules(sim::ScaleCurve curve = sim::ScaleCurve::Revamped, i32 edge_pct = kDefaultFavoredEdgePct,
                         i32 spell_crit_pct = 0) noexcept
        : m_curve(curve), m_favored_edge_pct(edge_pct), m_spell_crit_pct(spell_crit_pct) {}

    [[nodiscard]] StrView RulesetName() const noexcept override { return kModernRulesetName; }
    [[nodiscard]] i64 ComputeDamage(const ResolvedAttributes& attacker, const ResolvedAttributes& defender,
                                    const SpellPrototype* spell, bool is_ally_attacker, const Vitals& attacker_vitals,
                                    sim::DeterministicRng& rng) const override;
    [[nodiscard]] bool CheckHit(f64 accuracy_pct, const ResolvedAttributes& defender, bool is_ally_attacker,
                                sim::DeterministicRng& rng) const override;
    [[nodiscard]] bool CheckHitWithAttacker(f64 accuracy_pct, const ResolvedAttributes& attacker,
                                            const ResolvedAttributes& defender, bool is_ally_attacker,
                                            sim::DeterministicRng& rng, bool overdrive_boost = false) const override;
    [[nodiscard]] bool CheckEscape(const ResolvedAttributes& runner, i64 avg_enemy_agility, u32 attempts,
                                   sim::DeterministicRng& rng, sim::PityAccumulator& pity) const override;
    [[nodiscard]] bool CheckExamineLearn(i32 base_denom, u32 attempts, sim::DeterministicRng& rng,
                                         sim::PityAccumulator& pity) const override;
    [[nodiscard]] bool LastWasCrit() const noexcept override { return m_last_crit; }

private:
    sim::ScaleCurve m_curve = sim::ScaleCurve::Revamped;
    i32 m_favored_edge_pct = kDefaultFavoredEdgePct;
    i32 m_spell_crit_pct = 0;
    mutable bool m_last_crit = false;
};

struct BattleContext {
    sim::DeterministicRng rng{kDefaultBattleRngSeed, sim::RngMode::Modern};
    sim::PityAccumulator escape_pity{};
    sim::PityAccumulator learn_pity{};
    std::unique_ptr<IBattleRules> rules;
    BattleTurnRegenConfig turn_regen{};
    sim::EventBus* event_bus = nullptr;
    u32 round_index = 0u;
    bool last_compute_crit = false;
    core::SmallVector<entt::entity, kInlineTurnHistoryCapacity> turn_history;

    BattleContext();
    void SetRules(std::unique_ptr<IBattleRules> next_rules) noexcept;
};

// Returns true if any alive IsBossPart with blocks_core == true references boss.
[[nodiscard]] bool IsBossCoreBlocked(const entt::registry& reg, entt::entity boss);

// Evaluates BossPhaseGraph thresholds against current HP ratio and emits BossPhaseChangedEvent.
Opt<BossPhase> EvaluateBossPhases(entt::registry& reg, entt::entity boss, sim::EventBus* bus = nullptr);

// Attaches an affix's modifiers, propagates its aura socket to eligible combatants, and emits trigger events.
void ApplyAffix(entt::registry& reg, entt::entity target, const AffixPrototype& affix, sim::EventBus* bus = nullptr);

// Advances ATB across all alive IsAlly and IsEnemy entities, assigns IsCurrentTurn (and WaitingForInput
// for allies), resets the selected actor's ATB, optionally applies turn regen, and returns the active entity.
entt::entity AdvanceTurnQueue(entt::registry& reg, f64 dt_step = kDefaultTurnDtSec, sim::EventBus* bus = nullptr);

// Resolves a spell across targets via the active IBattleRules in BattleContext and emits SpellCastEvent.
SpellCastEvent ExecuteSpell(entt::registry& reg, entt::entity caster, Span<const entt::entity> targets,
                            const SpellPrototype& spell, sim::EventBus* bus = nullptr);

} // namespace bof3::systems
