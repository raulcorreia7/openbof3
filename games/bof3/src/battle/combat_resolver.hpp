#pragma once

// Retail BOF3 combat math, all 6 formations, BattleDamage & BattleRewards rules, full SpellDispatchKind,
// passive Observe learning, Enhanced balance options, EventBus emission, and BattleDamageFxQueue popups.

#include <bof3/battle/battle_contracts.hpp>
#include <bof3/battle_damage.hpp>
#include <bof3/battle_rewards.hpp>
#include <bof3/components.hpp>
#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/types.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/rng_modes.hpp>

#include "../battle_damage_fx.hpp"
#include "../boss/boss_ai.hpp"
#include "../character/character_growth.hpp"
#include "../dragon/dragon_system.hpp"
#include "../magic/spell_timeline.hpp"

#include <array>
#include <entt/entity/registry.hpp>
#include <span>
#include <vector>

namespace bof3 {

using battle::FormationId;
using battle::FormationLayout3D;

inline constexpr i32 kDefaultSpellCritBasePct = 12;

struct CombatOptions {
    sim::RngMode rng_mode = sim::RngMode::Original;
    i32 dragon_trial = 0;
    bool spell_crit = false;
    i32 spell_crit_base_pct = kDefaultSpellCritBasePct;
    bool heal_on_undead = true;
    bool vanilla_caps = false;
    f64 xp_scale = 1.0;
    f64 enemy_hp_scale = 1.0;
};

struct CombatFlags {
    bool charging = false;
    bool guarding = false;
    bool observing = false;
    bool undead = false;
    bool boss = false;
    bool can_counter = false;
    u8 reprisal_pct = 0u;
    u8 combo_hits = 1u;
    u32 enemy_id = 0u;
    u32 character_id = 0u;
    u32 last_observed_skill = 0u;
    bool demon_weapon = false;
    bool dragon_weapon = false;
    bool demon_target = false;
    bool dragon_target = false;
    bool damage_immune = false;
    bool skip_def_reduction = false;
};

struct ExamineReport {
    bool valid = false;
    entt::entity target = entt::null;
    Str name{};
    i64 hp = 0;
    i64 max_hp = 0;
    i64 ap = 0;
    i64 max_ap = 0;
    i64 level = 1;
    std::array<u8, ElementalAffinity::kElementCount> resistances{};
    Loot drop{};
    Loot steal{};
};

struct ObserveOutcome {
    bool attempted = false;
    bool learned = false;
    u32 skill_id = 0u;
    u8 odds_out_of_256 = 0u;
};

struct StealOutcome {
    bool attempted = false;
    bool succeeded = false;
    u32 item_id = 0u;
    u32 category = 0u;
};

struct EscapeOutcome {
    bool attempted = false;
    bool escaped = false;
    u8 chance = 0u;
};

struct ActionOutcome {
    bool executed = false;
    bool hit = false;
    bool critical = false;
    bool healed = false;
    bool undead_reversed = false;
    bool fainted = false;
    bool countered = false;
    bool transformed = false;
    bool status_applied = false;
    bool buff_applied = false;
    i64 total_amount = 0;
    i64 ap_drained = 0;
    u8 hits_landed = 0u;
    ExamineReport examine{};
    StealOutcome steal{};
    EscapeOutcome escape{};
    ObserveOutcome observe{};
};

struct RewardItemDrop {
    u32 item_id = 0u;
    u32 category = 0u;
};

struct RewardSummary {
    i64 total_xp = 0;
    i64 total_zenny = 0;
    std::vector<RewardItemDrop> drops{};
    std::vector<LevelUpSummary> level_ups{};
};

class CombatResolver {
public:
    CombatResolver(const SpellTimelineTable* spells = nullptr, const DragonSystem* dragons = nullptr,
                   const CharacterGrowth* growth = nullptr) noexcept
        : m_spells(spells), m_dragons(dragons), m_growth(growth) {}

    void SetActiveField(const FieldMap* field) noexcept { m_active_field = field; }
    [[nodiscard]] const FieldMap* ActiveField() const noexcept { return m_active_field; }
    void SetPendingGenes(Span<const GeneId> genes) { m_pending_genes.assign(genes.begin(), genes.end()); }
    void ClearPendingGenes() noexcept { m_pending_genes.clear(); }

    [[nodiscard]] static const FormationLayout3D& FormationSpec(FormationId id) noexcept;
    [[nodiscard]] static StrView FormationName(FormationId id) noexcept;
    [[nodiscard]] static const Enemy* FindEnemyDef(const GameContent* content, const FieldMap* active_field,
                                                   u32 id) noexcept;

    // Applies authentic retail BOF3 formation modifiers to resolved party attributes.
    static void ApplyFormationBonuses(entt::registry& reg, Span<const entt::entity> party_slots, FormationId id);

    // Resolves a single committed action (Attack, Ability, Dragon, Item, Defend, Observe, Charge, Examine, Escape).
    ActionOutcome ResolveAction(entt::registry& reg, const GameContent* content, entt::entity actor,
                                const CommandChoice& choice, Span<const entt::entity> allies,
                                Span<const entt::entity> enemies, FormationId formation, u8 escape_attempts,
                                bool is_scripted, const CombatOptions& opts, sim::DeterministicRng& rng,
                                sim::EventBus* bus = nullptr, BattleDamageFxQueue* fx = nullptr,
                                const sim::RulePipelineRegistry* rules = nullptr);

    // Attempts retail Observe skill learning (with Modern/Lucky pity protection).
    ObserveOutcome AttemptObserveLearn(entt::registry& reg, entt::entity observer, const Ability& ability, bool is_peco,
                                       const CombatOptions& opts, sim::DeterministicRng& rng);

    // Attempts enemy item steal respecting RngMode and Dragon Trial drop/steal bonuses.
    static StealOutcome AttemptSteal(const Enemy& enemy, const CombatOptions& opts, sim::DeterministicRng& rng);

    // Computes escape chance and rolls escape (scripted fights cannot be escaped).
    static EscapeOutcome AttemptEscape(const entt::registry& reg, Span<const entt::entity> allies,
                                       Span<const entt::entity> enemies, u8 attempt_number, bool is_scripted,
                                       bool preemptive, const CombatOptions& opts, sim::DeterministicRng& rng,
                                       sim::PityAccumulator& escape_pity,
                                       const sim::RulePipelineRegistry* rules = nullptr);

    // Builds an Examine inspection report for an enemy combatant.
    static ExamineReport BuildExamineReport(const entt::registry& reg, const Enemy* enemy_def,
                                            entt::entity target) noexcept;

    // Computes rewards (XP, zenny, drops) via BattleRewards and routes party level-ups through CharacterGrowth.
    RewardSummary AwardVictory(entt::registry& reg, const sim::PrototypeDb& catalog, Span<const Enemy> defeated_enemies,
                               Span<const entt::entity> party_entities, Span<const StrView> party_slugs,
                               const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus = nullptr,
                               const sim::RulePipelineRegistry* rules = nullptr) const;

    // Applies end-of-round poison damage using retail BattlePoisonDamage.
    static i64 ApplyPoisonTick(entt::registry& reg, entt::entity actor, sim::EventBus* bus = nullptr,
                               BattleDamageFxQueue* fx = nullptr, const sim::RulePipelineRegistry* rules = nullptr);

private:
    struct PhysicalRollContext {
        const systems::ResolvedAttributes& atk;
        const systems::ResolvedAttributes& def;
        entt::entity attacker = entt::null;
        entt::entity defender = entt::null;
        u32 party_defense = 0u;
        u16 target_status = 0u;
        bool charging = false;
        bool guarding = false;
        FormationId formation = FormationId::Normal;
        bool target_is_ally = false;
        CombatFlags atk_flags{};
        CombatFlags def_flags{};
    };

    ActionOutcome ResolveAttack(entt::registry& reg, entt::entity actor, entt::entity target,
                                Span<const entt::entity> allies, FormationId formation, const CombatOptions& opts,
                                sim::DeterministicRng& rng, sim::EventBus* bus, BattleDamageFxQueue* fx,
                                const sim::RulePipelineRegistry* rules);
    bool ResolveSingleAttackHit(entt::registry& reg, entt::entity actor, entt::entity target,
                                const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                                u32 party_defense, bool charging, bool guarding, FormationId formation,
                                bool target_is_ally, const CombatOptions& opts, sim::DeterministicRng& rng,
                                sim::EventBus* bus, BattleDamageFxQueue* fx, const sim::RulePipelineRegistry* rules,
                                ActionOutcome& out) const;
    void TryResolveCounter(entt::registry& reg, entt::entity actor, entt::entity target,
                           const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                           u32 party_defense, FormationId formation, bool target_is_ally, const CombatOptions& opts,
                           sim::DeterministicRng& rng, sim::EventBus* bus, BattleDamageFxQueue* fx,
                           const sim::RulePipelineRegistry* rules, ActionOutcome& out) const;
    ActionOutcome ResolveAbility(entt::registry& reg, const GameContent* content, entt::entity actor,
                                 const CommandChoice& choice, Span<const entt::entity> allies,
                                 Span<const entt::entity> enemies, FormationId formation, const CombatOptions& opts,
                                 sim::DeterministicRng& rng, sim::EventBus* bus, BattleDamageFxQueue* fx,
                                 const sim::RulePipelineRegistry* rules);
    static void ResolveHealOrReviveTarget(entt::registry& reg, entt::entity actor, entt::entity target,
                                          const Ability& ability, SpellDispatchKind dispatch,
                                          const systems::ResolvedAttributes& atk,
                                          const systems::ResolvedAttributes& def, const CombatOptions& opts,
                                          sim::EventBus* bus, BattleDamageFxQueue* fx, ActionOutcome& out);
    static void ResolveDamageOrDrainTarget(entt::registry& reg, entt::entity actor, entt::entity target,
                                           const Ability& ability, SpellDispatchKind dispatch,
                                           const systems::ResolvedAttributes& atk,
                                           const systems::ResolvedAttributes& def, const CombatOptions& opts,
                                           sim::DeterministicRng& rng, sim::EventBus* bus, BattleDamageFxQueue* fx,
                                           const sim::RulePipelineRegistry* rules, ActionOutcome& out);
    bool ResolveSpecialSpellTarget(entt::registry& reg, const GameContent* content, entt::entity target,
                                   const SpellTimelineDef* timeline, SpellDispatchKind dispatch,
                                   Span<const entt::entity> allies, Span<const entt::entity> enemies, bool is_scripted,
                                   const CombatOptions& opts, sim::DeterministicRng& rng,
                                   const sim::RulePipelineRegistry* rules, ActionOutcome& out) const;
    void ResolveAbilityTarget(entt::registry& reg, const GameContent* content, entt::entity actor, entt::entity target,
                              const Ability& ability, const SpellTimelineDef* timeline, SpellDispatchKind dispatch,
                              const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                              Span<const entt::entity> allies, Span<const entt::entity> enemies, bool is_scripted,
                              const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                              BattleDamageFxQueue* fx, const sim::RulePipelineRegistry* rules, ActionOutcome& out);
    void TryObserveOpposingCasters(entt::registry& reg, Span<const entt::entity> observers, const Ability& ability,
                                   const CombatOptions& opts, sim::DeterministicRng& rng, ActionOutcome& out);
    ActionOutcome ResolveTransformAction(entt::registry& reg, entt::entity actor, Span<const entt::entity> allies,
                                         const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus);
    ActionOutcome ResolveObserveAction(entt::registry& reg, const GameContent* content, entt::entity actor,
                                       const CombatOptions& opts, sim::DeterministicRng& rng);
    ActionOutcome ResolveExamineAction(const entt::registry& reg, const GameContent* content,
                                       entt::entity target) const noexcept;
    static ActionOutcome ResolveItem(entt::registry& reg, const GameContent* content, entt::entity actor,
                                     const CommandChoice& choice, const CombatOptions& opts, sim::EventBus* bus,
                                     BattleDamageFxQueue* fx);
    static void ApplyDamageAndEvents(entt::registry& reg, entt::entity attacker, entt::entity defender,
                                     i64 signed_delta, bool critical, bool missed, sim::EventBus* bus,
                                     BattleDamageFxQueue* fx, bool& out_fainted);
    static void SpawnPopup(BattleDamageFxQueue* fx, const entt::registry& reg, entt::entity target, i64 amount,
                           DamagePopupKind kind);
    [[nodiscard]] i32 ComputePhysicalBaseDamage(const PhysicalRollContext& ctx, i32 raw_power, i32 raw_def,
                                                i32 low_roll, sim::DeterministicRng& rng) const noexcept;
    [[nodiscard]] i64 RollPhysicalDamage(const PhysicalRollContext& ctx, const CombatOptions& opts,
                                         sim::DeterministicRng& rng, const sim::RulePipelineRegistry* rules,
                                         bool& out_crit) const;
    static i64 RollMagicDamage(const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                               entt::entity attacker, entt::entity defender, const Ability& ability,
                               const ElementalAffinity* affinity, const CombatOptions& opts, sim::DeterministicRng& rng,
                               const sim::RulePipelineRegistry* rules, bool& out_crit);
    static bool TargetIsUndead(const entt::registry& reg, entt::entity target) noexcept;

    const SpellTimelineTable* m_spells = nullptr;
    const DragonSystem* m_dragons = nullptr;
    const CharacterGrowth* m_growth = nullptr;
    const FieldMap* m_active_field = nullptr;
    BattleDamage m_damage_rules{};
    BattleRewards m_reward_rules{};
    sim::PityAccumulator m_observe_pity{};
    std::vector<GeneId> m_pending_genes{};
};

} // namespace bof3
