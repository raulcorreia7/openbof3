#pragma once

// Pure headless C++23 Battle Turn Machine data model, typed actions, validation
// results, and EventBus lifecycle events.
// Zero GPU, zero audio device, zero filesystem, zero decomp headers.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <vector>

namespace bof3::sim_battle {

using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrID;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

// Canonical party formations matching retail battle stat and target-weight rules.
enum class PartyFormation : u8 {
    Normal = 0u,
    Attack = 1u,
    Defense = 2u,
    Chain = 3u,
    Magic = 4u,
    Refuge = 5u,
};

enum class CombatantSide : u8 {
    Party = 0u,
    Enemy = 1u,
};

enum class BattlePhase : u8 {
    Uninitialized = 0u,
    Entrance = 1u,
    CommandSelect = 2u,
    TurnSetup = 3u,
    ExecutingTurns = 4u,
    RoundEnd = 5u,
    Finished = 6u,
};

enum class BattleOutcome : u8 {
    InProgress = 0u,
    Victory = 1u,
    Defeat = 2u,
    Escaped = 3u,
};

enum class ExTurnMode : u8 {
    None = 0u,
    Party = 1u,
    Enemy = 2u,
    Both = 3u,
};

enum class BattleCommandType : u8 {
    None = 0u,
    Attack = 1u,
    Defend = 2u,
    Escape = 3u,
    Ability = 4u,
    Item = 5u,
    Examine = 6u,
    DragonAccession = 7u,
    DragonRevert = 8u,
};

enum class TargetScope : u8 {
    Single = 0u,
    Self = 1u,
    PartySide = 2u,
    EnemySide = 3u,
    BothSides = 4u,
};

// Canonical bitmask flags for enemy AI capabilities (Enemy.event_flags).
inline constexpr u16 kEnemyFlagTargetAllies = 1u << 0u;
inline constexpr u16 kEnemyFlagReprisal = 1u << 1u;
inline constexpr u16 kEnemyFlagEvade = 1u << 2u;
inline constexpr u16 kEnemyFlagCritical = 1u << 3u;
inline constexpr u16 kEnemyFlagTargetWeakest = 1u << 4u;
inline constexpr u16 kEnemyFlagCanAbility = 1u << 5u;
inline constexpr u16 kEnemyFlagCanEscape = 1u << 6u;
inline constexpr u16 kEnemyFlagCanDefend = 1u << 7u;

// Canonical ability targeting and trait bits matching GAME.EMI records.
inline constexpr u8 kAbilityTargetNoHitReact = 1u << 2u;
inline constexpr u8 kAbilityTargetAll = 1u << 4u;
inline constexpr u8 kAbilityTargetOpponent = 1u << 5u;
inline constexpr u8 kAbilityTargetSelect = 1u << 6u;
inline constexpr u8 kAbilityTargetBothSides = 1u << 7u;

inline constexpr u8 kAbilityFlagElementDeath = 1u << 0u;
inline constexpr u8 kAbilityFlagLearnable = 1u << 1u;
inline constexpr u8 kAbilityFlagSilenceable = 1u << 2u;
inline constexpr u8 kAbilityFlagPhysical = 1u << 3u;
inline constexpr u8 kAbilityFlagAffectsStats = 1u << 4u;

inline constexpr u32 kAbilityFocusId = 39u;
inline constexpr u32 kAbilityMeditationId = 163u;
inline constexpr u32 kAbilityAccessionId = 151u;
inline constexpr u32 kAbilityTimedBlowId = 161u;
inline constexpr u32 kAbilityRestoreFormId = 217u;
inline constexpr u32 kAbilityRecallId = 36u;
inline constexpr u32 kAbilityMagicShuffleId = 37u;
inline constexpr u32 kAbilityTrumpId = 140u;

inline constexpr u8 kCharacterIdPeco = 6u;
inline constexpr u8 kEnemyFamilyDragon = 1u;
inline constexpr u8 kEnemyFamilyDemon = 4u;

// Canonical combatant lookup tables verified 1:1 against bof3-decomp.
inline constexpr std::array<u8, 36u> kAiActionSlots{{
    0x00u, 0x55u, 0xAAu, 0xFFu, 0x40u, 0x80u, 0xC0u, 0x15u, 0x95u, 0xD5u, 0x2Au, 0x6Au,
    0xEAu, 0x3Fu, 0x7Fu, 0xBFu, 0x50u, 0xA0u, 0xF0u, 0xA5u, 0xF5u, 0xFAu, 0x90u, 0xD0u,
    0xE0u, 0x45u, 0xC5u, 0xE5u, 0x4Au, 0xCAu, 0xDAu, 0x4Fu, 0x8Fu, 0x9Fu, 0xE4u, 0x00u,
}};

inline constexpr std::array<std::array<u8, 2u>, 3u> kPartialPartyTargetWeights{{
    {{9u, 7u}},
    {{12u, 4u}},
    {{8u, 8u}},
}};

inline constexpr std::array<std::array<u8, 3u>, 6u> kFullPartyTargetWeights{{
    {{6u, 6u, 4u}},
    {{10u, 3u, 3u}},
    {{6u, 5u, 5u}},
    {{8u, 5u, 3u}},
    {{6u, 6u, 4u}},
    {{8u, 5u, 3u}},
}};

inline constexpr std::array<u8, 8u> kLearnOddsStandard{{1u, 2u, 4u, 8u, 12u, 16u, 24u, 48u}};
inline constexpr std::array<u8, 8u> kLearnOddsPeco{{1u, 2u, 3u, 6u, 8u, 12u, 18u, 36u}};
inline constexpr std::array<u8, 8u> kEnemyDropChances{{0u, 0u, 1u, 3u, 7u, 31u, 127u, 255u}};

struct TargetSpec {
    bool operator==(const TargetSpec&) const = default;
    TargetScope scope = TargetScope::Single;
    u32 slot = 0u;

    [[nodiscard]] static constexpr TargetSpec SingleSlot(u32 target_slot) noexcept {
        return TargetSpec{.scope = TargetScope::Single, .slot = target_slot};
    }
    [[nodiscard]] static constexpr TargetSpec SelfTarget(u32 actor_slot) noexcept {
        return TargetSpec{.scope = TargetScope::Self, .slot = actor_slot};
    }
    [[nodiscard]] static constexpr TargetSpec AllParty() noexcept {
        return TargetSpec{.scope = TargetScope::PartySide, .slot = 0u};
    }
    [[nodiscard]] static constexpr TargetSpec AllEnemies() noexcept {
        return TargetSpec{.scope = TargetScope::EnemySide, .slot = 0u};
    }
    [[nodiscard]] static constexpr TargetSpec Everyone() noexcept {
        return TargetSpec{.scope = TargetScope::BothSides, .slot = 0u};
    }
};

struct EnemyDropSlot {
    u16 item_id = 0u;
    u8 category = 0u;
    u8 rate = 0u;
    u8 flags = 0u;
};

struct EnemyReactionRule {
    u8 condition = 99u; // 99 = BATTLE_EVENT_NONE
    u8 effect_type = 0u;
    u8 selector = 0u;
    u8 value = 0u;
    u8 choice_ai = 0u;
    i16 message_id = 0;
    std::array<u32, 8u> skills{};
};

struct DragonFormBackup {
    bool active = false;
    u8 form_id = 0u;
    u8 palette_id = 0u;
    i64 initial_ap_cost = 0;
    i64 per_round_ap_upkeep = 0;
    i64 saved_max_hp = 0;
    i64 saved_max_ap = 0;
    sim_rules::BattlerBaseStats saved_base{};
    std::vector<u32> saved_abilities{};
};

struct Combatant {
    u32 slot = 0u;
    CombatantSide side = CombatantSide::Party;
    Str prototype_id{};
    Str name{};
    u8 character_id = 0u; // Playable character ID (for party) or enemy type index
    u8 enemy_family = 0u; // 0 = none, 1 = dragon, 4 = demon
    u32 boss_special_id = 0u;
    bool is_boss = false;
    bool active = true;
    bool escaped = false;
    bool identified = false;

    i64 level = 1;
    i64 hp = 100;
    i64 max_hp = 100;
    i64 ap = 50;
    i64 max_ap = 50;
    u8 fatigue = 0u;
    u8 willpower = 0u;

    sim_rules::BattlerBaseStats base{};
    sim_rules::BattlerBaseStats stats{};
    std::array<i8, 8u> stat_multipliers{};

    u16 status = 0u;
    u16 weapon_elements = 0u;
    bool weapon_demon_slayer = false;
    bool weapon_dragon_slayer = false;
    bool has_beast_spear = false;
    bool has_life_armor = false;
    u32 regen_accessory_count = 0u;

    // Active round/turn flags.
    bool defending = false;
    bool examining = false;
    u32 examine_target_slot = 0u;
    bool immune = false;
    bool damage_halved = false;
    bool forced_reprisal = false;
    bool power_boost = false;
    bool meditation = false;
    bool always_hits = false;
    bool charging = false;
    bool dragon_form_queued = false;
    bool dragon_form_new = false;
    bool berserk_kaiser = false;
    bool controlled_kaiser = false;
    bool selection_bonus = false;
    bool zero_holy_resist = false;
    bool zero_fire_resist = false;
    bool suppression_exempt = false;
    bool preemptive_turn = false;
    bool soul_gem_available = false;

    u8 focus_counter = 0u;
    u8 meditation_counter = 0u;
    u8 charge_counter = 0u;
    u8 status_counter = 0u;
    u8 recovery_counter = 0u;

    // Enemy AI, drops, and data-driven reactions.
    u8 choice_ai = 0u;
    u16 event_flags = 0u;
    i64 reward_exp = 0;
    i64 reward_zenny = 0;
    std::array<EnemyDropSlot, 2u> drops{};
    std::array<u32, 8u> ai_skills{};
    std::vector<EnemyReactionRule> reactions{};
    u32 triggered_reactions_mask = 0u;
    u8 boss_phase_tier = 1u;

    // Learned and known skills/abilities.
    std::vector<u32> known_abilities{};
    std::vector<u32> learned_skills{};
    DragonFormBackup dragon{};

    [[nodiscard]] bool IsPlayer() const noexcept { return side == CombatantSide::Party; }
    [[nodiscard]] bool IsAlive() const noexcept {
        return active && !escaped && (status & sim_rules::kStatusKo) == 0u && hp > 0;
    }
    [[nodiscard]] bool IsBlocked() const noexcept { return !IsAlive(); }
    [[nodiscard]] bool CanAct() const noexcept {
        constexpr u16 kIncapacitated =
            sim_rules::kStatusKo | sim_rules::kStatusParalyzed | sim_rules::kStatusSleeping | sim_rules::kStatusEgg;
        return IsAlive() && (status & kIncapacitated) == 0u;
    }
    [[nodiscard]] bool IsDragonForm() const noexcept { return dragon.active; }
};

struct DroppedItem {
    u16 item_id = 0u;
    u8 category = 0u;
    u32 count = 1u;
};

struct BattleAction {
    u32 actor_slot = 0u;
    BattleCommandType command = BattleCommandType::None;
    TargetSpec target{};
    u32 ability_id = 0u;
    u32 item_id = 0u;
    u32 item_category = 0u;
    std::vector<u8> dragon_genes{};
    bool force_critical = false;
    bool operator==(const BattleAction&) const = default;
};

enum class ActionRejectReason : u8 {
    None = 0u,
    BattleNotActive,
    InvalidActorSlot,
    ActorIncapacitated,
    InvalidCommand,
    InvalidTargetSlot,
    InsufficientAp,
    Silenced,
    DragonFormRestricted,
    AlreadyInDragonForm,
    NotInDragonForm,
    InvalidDragonGenes,
    EscapeBlockedInScriptedBattle,
    AbilityNotFound,
};

struct ActionValidation {
    bool allowed = false;
    ActionRejectReason reason = ActionRejectReason::None;
    Str detail{};
};

struct TargetHitRecord {
    u32 target_slot = 0u;
    i64 hp_delta = 0; // positive = damage, negative = heal
    i64 ap_delta = 0; // positive = drain, negative = restore
    bool hit_landed = true;
    bool critical = false;
    bool defeated = false;
    u16 inflicted_statuses = 0u;
    u16 cured_statuses = 0u;
};

struct BattleTurnResult {
    bool executed = false;
    ActionValidation validation{};
    u32 actor_slot = 0u;
    BattleCommandType command = BattleCommandType::None;
    u32 resolved_ability_id = 0u;
    i64 ap_spent = 0;
    std::vector<TargetHitRecord> hits{};
    bool reprisal_triggered = false;
    u32 reprisal_actor_slot = 0u;
    i64 reprisal_damage = 0;
    bool skill_learned = false;
    u32 learner_slot = 0u;
    u32 learned_ability_id = 0u;
    bool escaped = false;
    bool dragon_transformed = false;
    bool dragon_reverted = false;
    u8 dragon_form_id = 0u;
    u32 reactions_triggered = 0u;
    BattleOutcome outcome = BattleOutcome::InProgress;
};

struct RoundEndSummary {
    u32 round_completed = 0u;
    ExTurnMode ex_turn_mode = ExTurnMode::None;
    u32 berserk_penalties = 0u;
    u32 eggs_hatched = 0u;
    u32 sleep_recoveries = 0u;
    u32 confusion_recoveries = 0u;
    u32 poison_ticks = 0u;
    u32 regen_ticks = 0u;
    u32 dragon_ap_drains = 0u;
    u32 dragon_reverts = 0u;
    BattleOutcome outcome = BattleOutcome::InProgress;
};

struct BattleState {
    u32 encounter_id = 0u; // 0 = random battle; > 0 = scripted/boss encounter
    u32 area_id = 0u;
    bool scripted = false;
    u8 surprise = 0u; // 0 = normal, 1 = party initiative, 2 = enemy ambush
    PartyFormation formation = PartyFormation::Normal;
    bool formation_applied = false;
    bool has_midas_stone = false;

    BattlePhase phase = BattlePhase::Uninitialized;
    BattleOutcome outcome = BattleOutcome::InProgress;
    u32 round = 1u;
    u8 escape_attempts = 0u;
    u8 action_lock = 0u;
    u8 enemy_event_selector = 0u;
    ExTurnMode ex_turn_mode = ExTurnMode::None;

    bool influence_active = false;
    u32 influence_battler_slot = 0u;
    u32 influence_target_slot = 0u;

    u32 initial_enemy_count = 0u;
    u32 living_party_count = 0u;
    u32 living_enemy_count = 0u;

    i64 reward_exp = 0;
    i64 reward_zenny = 0;
    std::vector<DroppedItem> drops{};

    std::vector<Combatant> combatants{};
    std::vector<u32> turn_order{};
    usize turn_cursor = 0u;

    // Bitset of abilities learned by the party (supports retail 228+ and modded IDs).
    std::vector<u8> learned_ability_bits{};
    sim_rules::DeterministicRng rng{1u};

    [[nodiscard]] Combatant* FindCombatant(u32 slot) noexcept {
        for (auto& c : combatants) {
            if (c.slot == slot) return &c;
        }
        return nullptr;
    }

    [[nodiscard]] const Combatant* FindCombatant(u32 slot) const noexcept {
        for (const auto& c : combatants) {
            if (c.slot == slot) return &c;
        }
        return nullptr;
    }

    [[nodiscard]] bool HasLearnedAbility(u32 ability_id) const noexcept {
        const usize byte_idx = ability_id / 8u;
        if (byte_idx >= learned_ability_bits.size()) return false;
        return (learned_ability_bits[byte_idx] & static_cast<u8>(1u << (ability_id & 7u))) != 0u;
    }

    void MarkLearnedAbility(u32 ability_id) {
        const usize byte_idx = ability_id / 8u;
        if (byte_idx >= learned_ability_bits.size()) learned_ability_bits.resize(byte_idx + 1u, 0u);
        learned_ability_bits[byte_idx] |= static_cast<u8>(1u << (ability_id & 7u));
    }

    void RefreshLivingCounts() noexcept {
        living_party_count = 0u;
        living_enemy_count = 0u;
        for (const auto& c : combatants) {
            if (!c.IsAlive()) continue;
            if (c.IsPlayer()) {
                ++living_party_count;
            } else {
                ++living_enemy_count;
            }
        }
    }
};

// --- EventBus battle lifecycle events ---
struct BattleStartedEvent {
    u32 encounter_id = 0u;
    u32 party_count = 0u;
    u32 enemy_count = 0u;
    bool scripted = false;
};

struct RoundStartedEvent {
    u32 round = 1u;
    ExTurnMode ex_turn_mode = ExTurnMode::None;
};

struct TurnOrderBuiltEvent {
    u32 round = 1u;
    std::vector<u32> order{};
};

struct ExTurnGrantedEvent {
    u32 round = 1u;
    ExTurnMode mode = ExTurnMode::None;
    std::vector<u32> slots{};
};

struct ActionExecutedEvent {
    u32 actor_slot = 0u;
    BattleCommandType command = BattleCommandType::None;
    u32 ability_id = 0u;
    u32 hit_count = 0u;
};

struct DamageAppliedEvent {
    u32 attacker_slot = 0u;
    u32 target_slot = 0u;
    i64 hp_delta = 0;
    i64 ap_delta = 0;
    bool critical = false;
    bool defeated = false;
};

struct ReprisalTriggeredEvent {
    u32 defender_slot = 0u;
    u32 attacker_slot = 0u;
    i64 damage = 0;
};

struct SkillLearnedEvent {
    u32 learner_slot = 0u;
    u32 source_slot = 0u;
    u32 ability_id = 0u;
};

struct DragonTransformedEvent {
    u32 actor_slot = 0u;
    u8 form_id = 0u;
    u8 palette_id = 0u;
    i64 initial_ap_cost = 0;
};

struct DragonRevertedEvent {
    u32 actor_slot = 0u;
    u8 form_id = 0u;
    bool out_of_ap = false;
};

struct StatusTickedEvent {
    u32 slot = 0u;
    u16 status_mask = 0u;
    i64 hp_delta = 0;
    bool recovered = false;
};

struct EnemyReactionTriggeredEvent {
    u32 enemy_slot = 0u;
    u32 rule_index = 0u;
    u8 condition = 0u;
    u8 effect_type = 0u;
};

struct BossPhaseChangedEvent {
    u32 enemy_slot = 0u;
    u32 encounter_id = 0u;
    u8 old_phase = 1u;
    u8 new_phase = 1u;
};

struct SpellPipelineExecutedEvent {
    u32 caster_slot = 0u;
    u32 ability_id = 0u;
    Str spell_name{};
    i64 ap_cost = 0;
    u32 target_count = 0u;
};

struct BattleEndedEvent {
    u32 encounter_id = 0u;
    BattleOutcome outcome = BattleOutcome::InProgress;
    i64 reward_exp = 0;
    i64 reward_zenny = 0;
};

} // namespace bof3::sim_battle
