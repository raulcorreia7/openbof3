#pragma once

// 1:1 retail BOF3 combat resolver (namespace bof3::battle):
// physical/magic (with target magic defense)/status/offensive-vs-heal item/Examine/Escape,
// DivideExperienceAmongSurvivors, and Zenny + item drop deposition into Inventory.

#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/battle/ability_rules.hpp>
#include <bof3/systems/battle/battle_roster.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/battle/contracts.hpp>
#include <bof3/systems/core/rpg_formulas.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>

#include <utility>
#include <vector>

namespace bof3::core {
class CatalogView;
} // namespace bof3::core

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

// Retail ability IDs used by the command and combat systems.
inline constexpr u32 kAbilityCounter = 26u;
inline constexpr u32 kAbilityAccession = 151u;
inline constexpr u32 kAbilityBlind = 8u;
inline constexpr u32 kAbilityCharge = 15u;
inline constexpr u32 kAbilityWarShout = 38u;
inline constexpr u32 kAbilityFocus = 39u;
inline constexpr u32 kAbilityBerserk = 41u;
inline constexpr u32 kAbilityOvum = 52u;
inline constexpr u32 kAbilitySanctuary = 58u;
inline constexpr u32 kAbilityTarget = 61u;
inline constexpr u32 kAbilityWeretiger = 64u;
inline constexpr u32 kAbilityPilfer = 65u;
inline constexpr u32 kAbilityInfluence = 69u;
inline constexpr u32 kAbilityHeal = 70u;
inline constexpr u32 kAbilityRejuvenate = 71u;
inline constexpr u32 kAbilityRestore = 72u;
inline constexpr u32 kAbilityVitalize = 73u;
inline constexpr u32 kAbilityVigor = 74u;
inline constexpr u32 kAbilityPurify = 75u;
inline constexpr u32 kAbilityRaiseDead = 76u;
inline constexpr u32 kAbilityResurrect = 77u;
inline constexpr u32 kAbilityProtect = 82u;
inline constexpr u32 kAbilityShield = 83u;
inline constexpr u32 kAbilitySpeed = 84u;
inline constexpr u32 kAbilityMight = 85u;
inline constexpr u32 kAbilityBarrier = 86u;
inline constexpr u32 kAbilitySilence = 87u;
inline constexpr u32 kAbilitySlow = 88u;
inline constexpr u32 kAbilityBlunt = 89u;
inline constexpr u32 kAbilityWeaken = 90u;
inline constexpr u32 kAbilitySleep = 107u;
inline constexpr u32 kAbilityConfuse = 108u;
inline constexpr u32 kAbilityRemedy = 115u;
inline constexpr u32 kAbilityVenom = 130u;
inline constexpr u32 kAbilityParalyzer = 139u;
inline constexpr u32 kAbilitySnooze = 152u;
inline constexpr u32 kAbilityMeditation = 163u;
inline constexpr u32 kAbilityLastResort = 167u;
inline constexpr u32 kAbilityCure = 168u;
inline constexpr u32 kAbilityHealSkill = 174u;
inline constexpr u32 kAbilityRejuvenateSkill = 175u;
inline constexpr u32 kAbilityRestoreSkill = 176u;
inline constexpr u32 kAbilityVitalizeSkill = 177u;
inline constexpr u32 kAbilityVigorSkill = 178u;
inline constexpr u32 kAbilityPurifySkill = 179u;
inline constexpr u32 kAbilityRaiseDeadSkill = 180u;
inline constexpr u32 kAbilityResurrectSkill = 181u;
inline constexpr u32 kAbilityProtectSkill = 184u;
inline constexpr u32 kAbilityShieldSkill = 185u;
inline constexpr u32 kAbilitySpeedSkill = 186u;
inline constexpr u32 kAbilityMightSkill = 187u;
inline constexpr u32 kAbilityBarrierSkill = 188u;
inline constexpr u32 kAbilitySilenceSkill = 189u;
inline constexpr u32 kAbilitySlowSkill = 190u;
inline constexpr u32 kAbilityBluntSkill = 191u;
inline constexpr u32 kAbilityWeakenSkill = 192u;
inline constexpr u32 kAbilitySleepSkill = 209u;
inline constexpr u32 kAbilityConfuseSkill = 210u;
inline constexpr u32 kAbilityRemedySkill = 215u;
inline constexpr u32 kAbilitySteal = 216u;
inline constexpr u32 kAbilityRestoreForm = 217u;

inline constexpr u32 kCharacterIdPeco = 6u;
inline constexpr u16 kAbilityTraitLearnableMask = 1u << 1u;
inline constexpr u32 kDeathTouchRollMod = 12u;
inline constexpr u8 kDeathResistImmuneMin = 6u;
inline constexpr usize kDeathResistIndex = 7u;
inline constexpr u8 kMaxFocusStacks = 2u;
inline constexpr u8 kMaxMeditationStacks = 2u;
inline constexpr u8 kMaxWeretigerPartyAttackWeight = 5u;
inline constexpr u32 kWeretigerTargetRollMod = 20u;

// Retail g_BattleLearnOdds (standard party) & g_BattleLearnOddsPeco (1-in-N learn chances).
inline constexpr std::array<u8, 8> kBattleLearnOdds{1u, 2u, 4u, 8u, 12u, 16u, 24u, 48u};
inline constexpr std::array<u8, 8> kBattleLearnOddsPeco{1u, 2u, 3u, 6u, 8u, 12u, 18u, 36u};

enum class ItemEffectKind : u8 {
    HealHp = 0,
    HealAp = 1,
    Revive = 2,
    CureStatus = 3,
    OffensiveDamage = 4,
    Buff = 5,
    Debuff = 6,
};

struct SkillLearnOutcome {
    bool picked = false;
    bool learned = false;
    bool cant_learn_notice = false;
    BattlerId learner = kInvalidBattlerId;
    u32 ability_id = 0u;
};

struct CombatOptions {
    bool vanilla_caps = true;
    bool heal_on_undead = true;
    sim::RngMode rng_mode = sim::RngMode::Original;
    const CombatFormulas* formulas = nullptr;
    bool preemptive = false;
    bool midas_stone = false;
    const extras::ScalingRuntimeState* scaling = nullptr;
    const extras::GameplayFixes* fixes = nullptr;
    const core::CatalogView* catalog = nullptr;
    const party::PartyRoster* party_roster = nullptr;
    const party::DragonCatalog* dragon_catalog = nullptr;
    std::array<party::GeneId, party::kDragonMaxGenes> dragon_genes{
        party::GeneId::Empty,
        party::GeneId::Empty,
        party::GeneId::Empty,
    };
    InfluenceState* influence = nullptr;
    ::core::i32 party_avg_level = 1;
    const sim::RulePipelineRegistry* rules = nullptr;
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
    bool dragon_transformed = false;
    bool dragon_reverted = false;
    bool death_touch_ko = false;
    bool silenced_blocked = false;
    i64 total_amount = 0;
    usize hits_landed = 0u;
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
    explicit CombatResolver(const CombatFormulas& formulas) noexcept : m_formulas(formulas) {}

    void SetActiveField(const FieldMap* field) noexcept { m_active_field = field; }
    void SetCatalog(const core::CatalogView* catalog) noexcept { m_catalog = catalog; }
    [[nodiscard]] const core::CatalogView* Catalog() const noexcept { return m_catalog; }
    void SetFormulas(const CombatFormulas& formulas) noexcept { m_formulas = formulas; }
    [[nodiscard]] const CombatFormulas& Formulas() const noexcept { return m_formulas; }

    [[nodiscard]] static const FormationLayout3D& FormationSpec(FormationId id) noexcept;
    [[nodiscard]] static StrView FormationName(FormationId id) noexcept;
    static void ApplyFormationBonuses(BattleRoster& roster, Span<const BattlerId> party_slots, FormationId id);

    [[nodiscard]] static bool TargetsOwnSide(const Ability& ability) noexcept;
    [[nodiscard]] static bool Revives(const Ability& ability) noexcept;
    [[nodiscard]] static bool SelfOnly(const Ability& ability) noexcept;
    [[nodiscard]] static bool Silenced(const Ability& ability) noexcept;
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
                                sim::EventBus* bus = nullptr, const Ability* skill = nullptr) const;

    static ActionOutcome ResolveMagic(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                      const CommandChoice& choice, Span<const BattlerId> allies,
                                      Span<const BattlerId> enemies, FormationId formation, const CombatOptions& opts,
                                      sim::DeterministicRng& rng, sim::EventBus* bus = nullptr,
                                      party::Inventory* inventory = nullptr, const FieldMap* active_field = nullptr);

    static ActionOutcome ResolveDragon(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                       const CommandChoice& choice, Span<const BattlerId> allies,
                                       Span<const BattlerId> enemies, FormationId formation, const CombatOptions& opts,
                                       sim::DeterministicRng& rng, sim::EventBus* bus = nullptr,
                                       party::Inventory* inventory = nullptr, const FieldMap* active_field = nullptr);

    static ActionOutcome ResolveItem(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                     const CommandChoice& choice, FormationId formation, const CombatOptions& opts,
                                     sim::DeterministicRng& rng, party::Inventory* inventory = nullptr,
                                     sim::EventBus* bus = nullptr);

    // Retail Battle_AddStatus with full status mutual exclusion & immunity rules.
    [[nodiscard]] static bool ApplyStatusWithExclusion(BattleRoster& roster, BattlerId target,
                                                       u16 status_mask) noexcept;

    // Retail BMagic_PilferStart 9-tier AGI-difference steal multiplier & 256-scale roll.
    [[nodiscard]] static i32 PilferAgiScale(i64 agi_diff) noexcept;
    [[nodiscard]] static bool RollPilferSuccess(i64 attacker_agi, i64 defender_agi, u8 steal_rate_rank,
                                                sim::DeterministicRng& rng) noexcept;

    // Retail Battle_CheckInfluenceTarget & Battle_PickBerserkTarget (Rei Weretiger).
    [[nodiscard]] static BattlerId ResolveInfluenceTarget(const BattleRoster& roster, const InfluenceState& influence,
                                                          BattlerId acting, BattlerId chosen_target, bool is_aoe,
                                                          bool self_only) noexcept;
    [[nodiscard]] static BattlerId PickWeretigerTarget(const BattleRoster& roster, BattlerId actor,
                                                       Span<const BattlerId> allies, Span<const BattlerId> enemies,
                                                       sim::DeterministicRng& rng);

    // Retail Examine = Enemy Skill Learning (Battle_PickLearner + g_BattleLearnOdds + Battle_LearnSkill).
    [[nodiscard]] static SkillLearnOutcome
    PickSkillLearner(BattleRoster& roster, BattlerId enemy_caster, u32 ability_id, u8 learn_difficulty, bool learnable,
                     BattlerId direct_target, bool target_all, Span<const BattlerId> allies,
                     Span<const u32> party_learned_skills, sim::DeterministicRng& rng);
    [[nodiscard]] static SkillLearnOutcome LearnPendingSkills(BattleRoster& roster, Span<const BattlerId> allies,
                                                              u32 ability_id, bool learnable,
                                                              party::PartyRoster* party_roster = nullptr,
                                                              std::vector<u32>* party_learned_skills = nullptr);

    // Round-end retail helpers: dragon AP upkeep order, egg hatch (5 turns), Charge/Berserk KO (3 turns),
    // Sleep/Confusion-only auto-recovery (|| not &&), and Focus/Meditation reset.
    [[nodiscard]] static RoundEnd::DragonUpkeepOrderOutcome
    StepDragonUpkeep(BattleRoster& roster, BattlerId actor, i64 ap_regen, const CombatOptions& opts,
                     party::PartyRoster* party_roster = nullptr) noexcept;
    [[nodiscard]] static bool StepRoundEndEggHatch(BattleRoster& roster, BattlerId actor) noexcept;
    [[nodiscard]] static bool StepRoundEndBerserkCharge(BattleRoster& roster, BattlerId actor,
                                                        sim::EventBus* bus = nullptr);
    [[nodiscard]] static u32 TickRoundEndStatusRecovery(BattleRoster& roster, BattlerId actor,
                                                        sim::DeterministicRng& rng,
                                                        const StatusFade& fade_rules = {}) noexcept;
    static void ResetFocusAndMeditation(BattleRoster& roster, BattlerId actor, ActionKind kind, u32 action_id) noexcept;

    [[nodiscard]] static EscapeOutcome AttemptEscape(const BattleRoster& roster, Span<const BattlerId> allies,
                                                     Span<const BattlerId> enemies, u8 attempt_number, bool is_scripted,
                                                     bool preemptive, const CombatOptions& opts,
                                                     sim::DeterministicRng& rng,
                                                     const CombatFormulas* formulas = nullptr) noexcept;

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

    [[nodiscard]] static i64 ApplyPoisonTick(BattleRoster& roster, BattlerId actor, sim::EventBus* bus = nullptr);
    [[nodiscard]] static i64 ApplyPoisonTick(BattleRoster& roster, BattlerId actor, const CombatFormulas& formulas,
                                             sim::EventBus* bus = nullptr,
                                             const sim::RulePipelineRegistry* rules = nullptr);
    [[nodiscard]] static bool TargetIsUndead(const BattleRoster& roster, BattlerId target) noexcept;
    static void ApplyDamageAndEvents(BattleRoster& roster, BattlerId attacker, BattlerId defender, i64 signed_delta,
                                     bool critical, bool missed, sim::EventBus* bus, bool& out_fainted);

private:
    [[nodiscard]] const Enemy* FindEnemyDef(const GameContent* content, u32 id) const noexcept;

    CombatFormulas m_formulas{};
    const FieldMap* m_active_field = nullptr;
    const core::CatalogView* m_catalog = nullptr;
};

} // namespace bof3::battle
