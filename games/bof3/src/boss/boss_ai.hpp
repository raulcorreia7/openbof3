#pragma once

// All 35 boss AI behavior descriptors, 35-pattern enemy Tactics evaluator, reactions, BossRules helpers,
// and Observe learn odds.

#include <bof3/boss_rules.hpp>
#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/types.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>

#include <array>
#include <entt/entity/registry.hpp>
#include <span>

namespace bof3 {

inline constexpr usize kBossDescriptorCount = 35u;
inline constexpr usize kEnemyTacticsPatternCount = 35u;
inline constexpr usize kBattleLearnOddsCount = 16u;
inline constexpr usize kDefaultFormationPartyWidth = 3u;
inline constexpr u8 kEnemyEventFlagAll = 0x07u;
inline constexpr i64 kDefaultEnemyIntelligence = 10;
inline constexpr u8 kDefaultLivingPartyCount = 3u;

enum class EnemyChoiceKind : u8 {
    Attack = 0,
    Defend = 1,
    Escape = 2,
    Ability = 3,
};

enum class EnemyReactionTrigger : u8 {
    None = 0,
    HpBelow75 = 1,
    HpBelow50 = 2,
    HpBelow25 = 3,
    EveryNTurns = 4,
    HitByMagic = 5,
    HitByPhysical = 6,
    AllyFainted = 7,
};

struct BossDescriptor {
    u32 overlay_id = 0u;
    u32 encounter_id = 0u;
    StrView overlay_name{};
    bool has_phase_transitions = false;
    bool has_signature_skill = false;
    bool observes_allowed = false;
    BossEnemySpec enemy_spec{};
    BossEncounterSpec encounter_spec{};
};

struct EnemyActionDecision {
    EnemyChoiceKind kind = EnemyChoiceKind::Attack;
    u32 skill_id = 0u;
    i32 target_party_slot = -1;
    bool used_tactics_fallback = false;
};

struct EnemyTacticsContext {
    u8 pattern_id = 0u;
    u8 event_flags = kEnemyEventFlagAll; // bit 0=defend, bit 1=escape, bit 2=ability
    i64 intelligence = kDefaultEnemyIntelligence;
    bool influenced = false;
    bool confused = false;
    bool charging = false;
    u32 turn_number = 0u;
    f64 hp_ratio = 1.0;
    u8 formation_id = 0u;
    u8 living_party_count = kDefaultLivingPartyCount;
    std::array<bool, kDefaultFormationPartyWidth> party_slot_alive{true, true, true};
    Span<const u32> skill_pool{};
};

struct BossReactionEvent {
    bool triggered = false;
    u32 skill_id = 0u;
    u32 reaction_pattern = 0u;
    bool counter_attack = false;
};

struct BossPhaseUpdate {
    bool changed = false;
    u32 previous_tier = 1u;
    u32 current_tier = 1u;
    bool allow_signature = false;
    bool escalate_aoe = false;
};

struct LearnEligibility {
    bool learnable = false;
    u8 odds_out_of_256 = 0u;
};

class BossAi {
public:
    BossAi();

    [[nodiscard]] const BossDescriptor* FindBoss(u32 overlay_id) const noexcept;
    [[nodiscard]] const BossDescriptor* FindByEncounter(u32 encounter_id) const noexcept;
    [[nodiscard]] Span<const BossDescriptor> AllBosses() const noexcept { return m_bosses; }

    // Decodes retail Enemy.action_flags (ENEMY_EVENT_ABILITY/ESCAPE/DEFEND bits 5..7) to event_flags bits 0..2.
    [[nodiscard]] static u8 DecodeEnemyEventFlags(u32 action_flags) noexcept;

    // Evaluates 35-pattern enemy Tactics (matching g_BattleAIActionSlots + Influence/Confused/Formation weighting).
    [[nodiscard]] static EnemyActionDecision ChooseAction(const EnemyTacticsContext& ctx,
                                                          sim::DeterministicRng& rng) noexcept;

    // Evaluates Enemy::reactions entries (HP thresholds, turn cadence, counters).
    [[nodiscard]] static BossReactionEvent EvaluateReactions(Span<const Tactics> reactions, f64 hp_ratio,
                                                             u32 turn_number, bool hit_by_magic, bool hit_by_physical,
                                                             bool ally_fainted, sim::DeterministicRng& rng) noexcept;

    // Evaluates boss HP phase change against BossRules and emits BossPhaseChanged on EventBus.
    [[nodiscard]] static BossPhaseUpdate UpdateBossPhase(entt::entity boss_entity, u32 ai_id, u32 previous_tier,
                                                         f64 hp_ratio, sim::EventBus* bus = nullptr);

    // BossRules forwarding helpers.
    [[nodiscard]] static BossEnemySpec EnemySpec(u32 ai_id, u8 var2 = 0u) noexcept;
    [[nodiscard]] static BossEncounterSpec EncounterSpec(u32 encounter_id) noexcept;
    [[nodiscard]] static BossPhaseHint EvaluatePhaseHint(u32 ai_id, f64 hp_ratio) noexcept;
    [[nodiscard]] static MineCollapse EvaluateMineCollapse(u32 ai_id, u32 encounter_id, u8 step, u16 shared_timer,
                                                           u8 actor_timer) noexcept;
    [[nodiscard]] static BossEndingDecision EvaluateEnding(u32 encounter_id, u8 result_flags,
                                                           u8 current_script_var0) noexcept;
    [[nodiscard]] static BossEndBattleDecision EvaluateEndBattle(u32 encounter_id) noexcept;

    // Formation-weighted target selector matching s_BattlePartialPartyTargetWeights / s_BattleFullPartyTargetWeights.
    [[nodiscard]] static i32 PickFormationTarget(u8 formation_id, u8 party_count, Span<const bool> slot_alive,
                                                 sim::DeterministicRng& rng) noexcept;

    // Retail Observe skill learning odds table (g_BattleLearnOdds).
    [[nodiscard]] static LearnEligibility CheckLearnEligibility(const Ability& ability, bool is_peco) noexcept;

private:
    std::array<BossDescriptor, kBossDescriptorCount> m_bosses{};
};

} // namespace bof3
