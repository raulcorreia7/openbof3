#pragma once

// 1:1 retail BOF3 combat resolver (namespace bof3::battle):
// physical/magic (with target magic defense)/status/offensive-vs-heal item/Examine/Escape,
// DivideExperienceAmongSurvivors, and Zenny + item drop deposition into Inventory.

#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/battle/battle_roster.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/battle/contracts.hpp>
#include <bof3/systems/core/rpg_formulas.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>

#include <utility>
#include <vector>

namespace bof3::extras {
struct GameplayFixes;
struct ScalingRuntimeState;
} // namespace bof3::extras

namespace bof3::battle {

using ::core::i64;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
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

struct CombatOptions {
    bool vanilla_caps = true;
    bool heal_on_undead = true;
    sim::RngMode rng_mode = sim::RngMode::Original;
    bool midas_stone = false;
    const extras::ScalingRuntimeState* scaling = nullptr;
    const extras::GameplayFixes* fixes = nullptr;
    ::core::i32 party_avg_level = 1;
};

struct PendingTurnItemRollback {
    ::core::StrID item_id{};
    u32 reserved_count = 0u;
    bool swapped_equip_mid_turn = false;
    u32 pre_swap_equip_id = 0u;
    u32 post_swap_equip_id = 0u;
};

struct ItemCancelOutcome {
    u32 restored_item_count = 0u;
    u32 active_equip_id = 0u;
    bool equip_preserved = true;
};

// Models cancelling a queued battle item command after swapping equipment mid-turn.
// fix_item_rollback=false matches classic rollback (reverts the mid-turn equip swap);
// fix_item_rollback=true preserves the new equipment while restoring the queued consumable.
[[nodiscard]] ItemCancelOutcome CancelQueuedTurnItem(const PendingTurnItemRollback& pending,
                                                     bool fix_item_rollback) noexcept;

struct EscapeOutcome {
    bool attempted = false;
    bool escaped = false;
    u8 chance = 0u;
};

struct ExamineReport {
    bool valid = false;
    BattlerId target = kInvalidBattlerId;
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
    bool item_stolen = false;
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
    static void ApplyFormationBonuses(BattleRoster& roster, Span<const BattlerId> party_slots, FormationId id);

    [[nodiscard]] static ItemEffectKind ClassifyBattleItem(const Item& item) noexcept;
    [[nodiscard]] static i64 DivideExperienceAmongSurvivors(i64 total_xp, usize survivor_count) noexcept;

    [[nodiscard]] i64 RollPhysicalDamage(const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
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

    ActionOutcome ResolveAttack(BattleRoster& roster, BattlerId actor, BattlerId target, Span<const BattlerId> allies,
                                FormationId formation, const CombatOptions& opts, sim::DeterministicRng& rng,
                                sim::EventBus* bus = nullptr) const;

    static ActionOutcome ResolveMagic(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                      const CommandChoice& choice, Span<const BattlerId> allies,
                                      Span<const BattlerId> enemies, FormationId formation, const CombatOptions& opts,
                                      sim::DeterministicRng& rng, sim::EventBus* bus = nullptr,
                                      party::Inventory* inventory = nullptr, const FieldMap* active_field = nullptr);

    static ActionOutcome ResolveItem(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                     const CommandChoice& choice, FormationId formation, const CombatOptions& opts,
                                     sim::DeterministicRng& rng, party::Inventory* inventory = nullptr,
                                     sim::EventBus* bus = nullptr);

    [[nodiscard]] static EscapeOutcome AttemptEscape(const BattleRoster& roster, Span<const BattlerId> allies,
                                                     Span<const BattlerId> enemies, u8 attempt_number, bool is_scripted,
                                                     bool preemptive, const CombatOptions& opts,
                                                     sim::DeterministicRng& rng) noexcept;

    [[nodiscard]] ExamineReport BuildExamineReport(const BattleRoster& roster, const GameContent* content,
                                                   BattlerId target) const noexcept;

    ActionOutcome ResolveAction(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                const CommandChoice& choice, Span<const BattlerId> allies,
                                Span<const BattlerId> enemies, FormationId formation, u8 escape_attempts,
                                bool is_scripted, const CombatOptions& opts, sim::DeterministicRng& rng,
                                party::Inventory* inventory = nullptr, sim::EventBus* bus = nullptr) const;

    // Divides EXP among surviving non-excluded party members (ceiling split),
    // deposits Zenny into inventory->currency, and deposits all rolled item drops into inventory.
    RewardSummary AwardVictory(BattleRoster& roster, Span<const Enemy> defeated_enemies,
                               Span<const BattlerId> party_actors, const CombatOptions& opts,
                               sim::DeterministicRng& rng, party::Inventory* inventory = nullptr,
                               sim::EventBus* bus = nullptr, party::PartyRoster* party_roster = nullptr) const;

    [[nodiscard]] static i64 ApplyPoisonTick(BattleRoster& roster, BattlerId actor,
                                             sim::EventBus* bus = nullptr) noexcept;
    [[nodiscard]] static bool TargetIsUndead(const BattleRoster& roster, BattlerId target) noexcept;
    static void ApplyDamageAndEvents(BattleRoster& roster, BattlerId attacker, BattlerId defender, i64 signed_delta,
                                     bool critical, bool missed, sim::EventBus* bus, bool& out_fainted) noexcept;

private:
    [[nodiscard]] const Enemy* FindEnemyDef(const GameContent* content, u32 id) const noexcept;

    BattleDamage m_damage_rules{};
    BattleRewards m_reward_rules{};
    const FieldMap* m_active_field = nullptr;
};

} // namespace bof3::battle
