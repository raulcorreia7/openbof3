#pragma once

// Retail BOF3 combat math, all 6 formations, Enhanced balance options, Observe/Examine/Charge/Escape/Steal,
// EventBus emission, and BattleDamageFxQueue floating popups.

#include <bof3/battle/battle_contracts.hpp>
#include <bof3/components.hpp>
#include <bof3/content.hpp>
#include <bof3/events.hpp>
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

struct CombatOptions {
    sim::RngMode rng_mode = sim::RngMode::Original;
    i32 dragon_trial = 0;
    bool spell_crit = false;
    i32 spell_crit_base_pct = 12;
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
    std::array<u8, 9> resistances{};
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
    i64 total_amount = 0;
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

    [[nodiscard]] static const FormationLayout3D& FormationSpec(FormationId id) noexcept;
    [[nodiscard]] static StrView FormationName(FormationId id) noexcept;

    // Applies authentic retail BOF3 formation modifiers to resolved party attributes.
    static void ApplyFormationBonuses(entt::registry& reg, Span<const entt::entity> party_slots, FormationId id);

    // Resolves a single committed action (Attack, Ability, Item, Defend, Observe, Charge, Examine, Escape).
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

    // Computes rewards (XP, zenny, drops) and routes party level-ups through CharacterGrowth.
    RewardSummary AwardVictory(entt::registry& reg, const sim::PrototypeDb& catalog, Span<const Enemy> defeated_enemies,
                               Span<const entt::entity> party_entities, Span<const StrView> party_slugs,
                               const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus = nullptr,
                               const sim::RulePipelineRegistry* rules = nullptr) const;

    // Applies end-of-round poison damage using retail BattlePoisonDamage.
    static i64 ApplyPoisonTick(entt::registry& reg, entt::entity actor, sim::EventBus* bus = nullptr,
                               BattleDamageFxQueue* fx = nullptr, const sim::RulePipelineRegistry* rules = nullptr);

private:
    ActionOutcome ResolveAttack(entt::registry& reg, entt::entity actor, entt::entity target, FormationId formation,
                                const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                BattleDamageFxQueue* fx, const sim::RulePipelineRegistry* rules);
    ActionOutcome ResolveAbility(entt::registry& reg, const GameContent* content, entt::entity actor,
                                 const CommandChoice& choice, Span<const entt::entity> allies,
                                 Span<const entt::entity> enemies, FormationId formation, const CombatOptions& opts,
                                 sim::DeterministicRng& rng, sim::EventBus* bus, BattleDamageFxQueue* fx,
                                 const sim::RulePipelineRegistry* rules);
    ActionOutcome ResolveItem(entt::registry& reg, const GameContent* content, entt::entity actor,
                              const CommandChoice& choice, const CombatOptions& opts, sim::EventBus* bus,
                              BattleDamageFxQueue* fx);
    void ApplyDamageAndEvents(entt::registry& reg, entt::entity attacker, entt::entity defender, i64 signed_delta,
                              bool critical, bool missed, sim::EventBus* bus, BattleDamageFxQueue* fx,
                              bool& out_fainted);
    static void SpawnPopup(BattleDamageFxQueue* fx, const entt::registry& reg, entt::entity target, i64 amount,
                           DamagePopupKind kind);
    static i64 RollPhysicalDamage(const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                                  entt::entity attacker, entt::entity defender, bool charging, bool guarding,
                                  FormationId formation, bool target_is_ally, const CombatOptions& opts,
                                  sim::DeterministicRng& rng, const sim::RulePipelineRegistry* rules, bool& out_crit);
    static i64 RollMagicDamage(const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                               entt::entity attacker, entt::entity defender, const Ability& ability,
                               const ElementalAffinity* affinity, const CombatOptions& opts, sim::DeterministicRng& rng,
                               const sim::RulePipelineRegistry* rules, bool& out_crit);
    static bool TargetIsUndead(const entt::registry& reg, entt::entity target) noexcept;

    const SpellTimelineTable* m_spells = nullptr;
    const DragonSystem* m_dragons = nullptr;
    const CharacterGrowth* m_growth = nullptr;
    sim::PityAccumulator m_observe_pity{};
};

} // namespace bof3
