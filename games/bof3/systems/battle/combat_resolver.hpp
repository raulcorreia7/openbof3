#pragma once

// 1:1 retail BOF3 combat resolver (namespace bof3::battle):
// physical/magic (with target magic defense)/status/offensive-vs-heal item/Examine/Escape,
// DivideExperienceAmongSurvivors, and Zenny + item drop deposition into Inventory.

#include <bof3/systems/battle/battle_contracts.hpp>
#include <bof3/systems/battle/battle_damage.hpp>
#include <bof3/systems/battle/battle_rewards.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/core/components.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/rpg_formulas.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/stats.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/assets/schema/content.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>

#include <array>
#include <entt/entity/registry.hpp>
#include <utility>
#include <vector>

namespace bof3::battle {

using ::core::u8;
using ::core::u16;
using ::core::u32;
using ::core::i64;
using ::core::usize;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
inline constexpr u32 kItemFlagOffensive = 1u << 0;
inline constexpr u32 kItemFlagHealAp = 1u << 1;
inline constexpr u32 kItemFlagRevive = 1u << 2;
inline constexpr u32 kItemFlagCureStatus = 1u << 3;
inline constexpr u32 kItemFlagBuff = 1u << 4;
inline constexpr u32 kItemFlagDebuff = 1u << 5;

inline constexpr u32 kItemEffectOffensiveMin = 100u;

enum class ItemEffectKind : u8 {
    HealHp = 0,
    HealAp = 1,
    Revive = 2,
    CureStatus = 3,
    OffensiveDamage = 4,
    Buff = 5,
    Debuff = 6,
};

struct CombatFlags {
    bool skip_def_reduction = false;
    bool demon_weapon = false;
    bool demon_target = false;
    bool dragon_weapon = false;
    bool dragon_target = false;
    bool damage_immune = false;
    bool undead = false;
    bool charging = false;
    bool can_counter = false;
    u8 reprisal_pct = 0u;
    u8 combo_hits = 1u;
};

struct ExperienceProgress {
    i64 total_exp = 0;
};

struct CombatOptions {
    bool vanilla_caps = true;
    bool heal_on_undead = true;
    sim::RngMode rng_mode = sim::RngMode::Original;
    bool midas_stone = false;
};

struct EscapeOutcome {
    bool attempted = false;
    bool escaped = false;
    u8 chance = 0u;
};

struct ExamineReport {
    bool valid = false;
    entt::entity target = entt::null;
    Str name{};
    i64 level = 1;
    i64 hp = 0;
    i64 max_hp = 0;
    i64 ap = 0;
    i64 max_ap = 0;
    std::array<u8, ElementalAffinity::kElementCount> resistances{};
    Loot drop{};
    Loot steal{};
};

struct ActionOutcome {
    bool executed = false;
    bool hit = false;
    bool critical = false;
    bool healed = false;
    bool undead_reversed = false;
    bool fainted = false;
    bool countered = false;
    bool status_applied = false;
    bool buff_applied = false;
    bool item_consumed = false;
    i64 total_amount = 0;
    u8 hits_landed = 0u;
    EscapeOutcome escape{};
    ExamineReport examine{};
};

struct RewardSummary {
    i64 total_xp = 0;
    i64 xp_per_survivor = 0;
    usize survivor_count = 0u;
    i64 total_zenny = 0;
    bool zenny_deposited = false;
    usize drops_deposited = 0u;
    std::vector<std::pair<u32, u32>> drops{};
};

class CombatResolver {
public:
    CombatResolver() = default;

    void SetActiveField(const FieldMap* field) noexcept { m_active_field = field; }

    [[nodiscard]] static const FormationLayout3D& FormationSpec(FormationId id) noexcept;
    [[nodiscard]] static StrView FormationName(FormationId id) noexcept;
    static void ApplyFormationBonuses(entt::registry& reg, Span<const entt::entity> party_slots, FormationId id);

    [[nodiscard]] static ItemEffectKind ClassifyBattleItem(const Item& item) noexcept;
    [[nodiscard]] static i64 DivideExperienceAmongSurvivors(i64 total_xp, usize survivor_count) noexcept;

    [[nodiscard]] i64 RollPhysicalDamage(const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                                         u32 party_defense, u16 target_status, bool charging, bool guarding,
                                         FormationId formation, bool target_is_ally, const CombatFlags& atk_flags,
                                         const CombatFlags& def_flags, const CombatOptions& opts,
                                         sim::DeterministicRng& rng, bool& out_crit) const noexcept;

    // Retail Battle_RollActionDamage: includes target magic defense (100 - target_int/5, floor 50),
    // elemental resistance (including absorb), 8-step variance table (85..120%), Defense formation, guard, immune.
    [[nodiscard]] static i64 RollMagicDamage(i64 base_power, i64 caster_int, i64 target_int, u16 elements,
                                             const ElementalAffinity* affinity, FormationId formation,
                                             bool target_is_ally, bool guarding, bool damage_immune,
                                             const CombatOptions& opts, sim::DeterministicRng& rng) noexcept;

    // Retail Battle_RollStatusHit: caster INT bonus vs target INT resistance + status resistance rank.
    [[nodiscard]] static bool RollStatusHit(i64 caster_int, i64 target_int, u8 status_resist_rank,
                                            sim::DeterministicRng& rng) noexcept;

    ActionOutcome ResolveAttack(entt::registry& reg, entt::entity actor, entt::entity target,
                                Span<const entt::entity> allies, FormationId formation, const CombatOptions& opts,
                                sim::DeterministicRng& rng, sim::EventBus* bus = nullptr) const;

    static ActionOutcome ResolveMagic(entt::registry& reg, const GameContent* content, entt::entity actor,
                                      const CommandChoice& choice, Span<const entt::entity> allies,
                                      Span<const entt::entity> enemies, FormationId formation,
                                      const CombatOptions& opts, sim::DeterministicRng& rng,
                                      sim::EventBus* bus = nullptr);

    static ActionOutcome ResolveItem(entt::registry& reg, const GameContent* content, entt::entity actor,
                                     const CommandChoice& choice, FormationId formation, const CombatOptions& opts,
                                     sim::DeterministicRng& rng, systems::Inventory* inventory = nullptr,
                                     sim::EventBus* bus = nullptr);

    [[nodiscard]] static EscapeOutcome AttemptEscape(const entt::registry& reg, Span<const entt::entity> allies,
                                                     Span<const entt::entity> enemies, u8 attempt_number,
                                                     bool is_scripted, bool preemptive, const CombatOptions& opts,
                                                     sim::DeterministicRng& rng) noexcept;

    [[nodiscard]] ExamineReport BuildExamineReport(const entt::registry& reg, const GameContent* content,
                                                   entt::entity target) const noexcept;

    ActionOutcome ResolveAction(entt::registry& reg, const GameContent* content, entt::entity actor,
                                const CommandChoice& choice, Span<const entt::entity> allies,
                                Span<const entt::entity> enemies, FormationId formation, u8 escape_attempts,
                                bool is_scripted, const CombatOptions& opts, sim::DeterministicRng& rng,
                                systems::Inventory* inventory = nullptr, sim::EventBus* bus = nullptr) const;

    // Divides EXP among surviving non-excluded party members (ceiling split),
    // deposits Zenny into inventory->currency, and deposits all rolled item drops into inventory.
    RewardSummary AwardVictory(entt::registry& reg, Span<const Enemy> defeated_enemies,
                               Span<const entt::entity> party_entities, const CombatOptions& opts,
                               sim::DeterministicRng& rng, systems::Inventory* inventory = nullptr,
                               sim::EventBus* bus = nullptr) const;

    [[nodiscard]] static i64 ApplyPoisonTick(entt::registry& reg, entt::entity actor,
                                             sim::EventBus* bus = nullptr) noexcept;
    [[nodiscard]] static bool TargetIsUndead(const entt::registry& reg, entt::entity target) noexcept;
    static void ApplyDamageAndEvents(entt::registry& reg, entt::entity attacker, entt::entity defender,
                                     i64 signed_delta, bool critical, bool missed, sim::EventBus* bus,
                                     bool& out_fainted) noexcept;

private:
    [[nodiscard]] const Enemy* FindEnemyDef(const GameContent* content, u32 id) const noexcept;

    BattleDamage m_damage_rules{};
    BattleRewards m_reward_rules{};
    const FieldMap* m_active_field = nullptr;
};

} // namespace bof3::battle
