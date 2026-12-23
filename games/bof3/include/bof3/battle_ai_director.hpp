#pragma once

// BoF3 battle and multi-phase boss AI coordinator combining sim::TicketCoordinator,
// sim::BehaviorTree, sim::StateMachine (HFSM), BossRules, and DragonTrial pacing.

#include <bof3/boss_rules.hpp>
#include <bof3/systems/world_tier.hpp>
#include <bof3/types.hpp>
#include <engine/sim/ai_tickets.hpp>
#include <engine/sim/behavior_tree.hpp>
#include <engine/sim/rng_modes.hpp>
#include <engine/sim/state_machine.hpp>

#include <span>
#include <vector>

namespace bof3 {

inline constexpr u64 kDefaultBattleAiSeed = 0xB0F3A1D12EC70001ULL;
inline constexpr f32 kDefaultEnemyBaseScore = 10.0f;
inline constexpr f32 kDefaultEnemyStarvationWeight = 2.0f;
inline constexpr u8 kDefaultEnemyPriorityTier = 1u;
inline constexpr u8 kBossSignaturePriorityTier = 10u;
inline constexpr f32 kBossSignatureBaseScore = 50.0f;

inline constexpr core::StrID kBossStateCombatRoot{"boss.combat"};
inline constexpr core::StrID kBossStatePhaseOne{"boss.phase_one"};
inline constexpr core::StrID kBossStatePhaseTwo{"boss.phase_two"};
inline constexpr core::StrID kBossStateEnraged{"boss.enraged"};
inline constexpr core::StrID kBossStateTransition{"boss.transition"};
inline constexpr core::StrID kBossStateDefeated{"boss.defeated"};
inline constexpr core::StrID kBossInterruptPhaseShift{"boss.phase_shift"};

inline constexpr core::StrID kBbEnemyCanActKey{"bof3.enemy.can_act"};

enum class EnemyAiRole : u8 {
    Melee = 0u,
    Ranged = 1u,
    AoE = 2u,
    Support = 3u,
    Debuff = 4u,
    Boss = 5u,
};

struct DirectorPacingInput {
    i32 dragon_trial_tier = systems::kDragonTrialNeutral;
    i32 party_avg_level = 1;
    i32 max_level = systems::kTrialLegacyCapLevel;
    f32 party_hp_ratio = 1.0f;
    f32 elapsed_sec = 0.0f;
    bool boss_enraged = false;
};

struct EnemyCombatantDesc {
    entt::entity entity = entt::null;
    EnemyAiRole role = EnemyAiRole::Melee;
    f32 base_score = kDefaultEnemyBaseScore;
    f32 starvation_weight = kDefaultEnemyStarvationWeight;
    u8 priority_tier = kDefaultEnemyPriorityTier;
    bool preemptible = true;
    bool alive = true;
    bool stunned = false;
    bool is_boss = false;
    u32 boss_ai_id = 0u;
    f64 hp_ratio = 1.0;
};

struct BattleAiAction {
    entt::entity entity = entt::null;
    sim::TicketPoolId pool_id{};
    sim::TicketHandle lease{};
    bool boss_signature = false;
    bool phase_preempted = false;
};

[[nodiscard]] sim::BuiltinTicketPool RoleToTicketPool(EnemyAiRole role) noexcept;
[[nodiscard]] sim::DirectorIntensity EvaluateDirectorIntensity(const DirectorPacingInput& input) noexcept;

// Coordinates enemy packs and multi-phase bosses with deterministic tickets, BT, and HFSM.
class BattleAiDirector {
public:
    BattleAiDirector();

    void Configure(const DirectorPacingInput& pacing, u64 rng_seed = kDefaultBattleAiSeed);
    void Reset(u64 rng_seed = kDefaultBattleAiSeed);
    void SetEnabled(bool enabled) noexcept { m_enabled = enabled; }
    [[nodiscard]] bool IsEnabled() const noexcept { return m_enabled; }

    bool RegisterEnemy(const EnemyCombatantDesc& desc);
    bool RegisterBoss(const EnemyCombatantDesc& desc);

    void UpdatePacing(const DirectorPacingInput& pacing);
    void UpdateBossHpRatio(f64 hp_ratio);
    u16 SetEntityStunned(entt::entity entity, bool stunned);
    u16 SetEntityDefeated(entt::entity entity);

    usize TickInto(f32 dt_sec, std::span<BattleAiAction> out_actions);
    [[nodiscard]] std::vector<BattleAiAction> Tick(f32 dt_sec);

    [[nodiscard]] const sim::TicketCoordinator& Coordinator() const noexcept { return m_coordinator; }
    [[nodiscard]] sim::TicketCoordinator& Coordinator() noexcept { return m_coordinator; }
    [[nodiscard]] const sim::DirectorIntensity& Director() const noexcept { return m_coordinator.Director(); }
    [[nodiscard]] u16 EffectiveCapacity(sim::BuiltinTicketPool pool) const noexcept;
    [[nodiscard]] u16 ActiveLeaseCount(sim::BuiltinTicketPool pool) const noexcept;
    [[nodiscard]] core::StrID BossStateId() const noexcept { return m_boss_hfsm.ActiveStateId(); }
    [[nodiscard]] u8 BossPhaseTier() const noexcept { return m_boss_phase_tier; }
    [[nodiscard]] u32 BossPhasePreemptCount() const noexcept { return m_phase_preempt_count; }
    [[nodiscard]] u32 RevokedTicketCount() const noexcept { return m_revoked_count; }
    [[nodiscard]] usize CombatantCount() const noexcept { return m_slots.size(); }
    [[nodiscard]] bool HasBoss() const noexcept { return m_boss_entity != entt::null; }
    void CaptureSnapshot(sim::TicketSnapshot& out_snapshot) const noexcept;

private:
    struct EnemySlot {
        entt::entity entity = entt::null;
        EnemyAiRole role = EnemyAiRole::Melee;
        sim::TicketPoolId pool_id{};
        sim::Blackboard blackboard{};
        sim::BtInstance bt_instance{};
        bool is_boss = false;
        bool alive = true;
        bool stunned = false;
    };

    struct BossRuntimeContext {
        f64 hp_ratio = 1.0;
        u8 target_phase_tier = 1u;
        bool alive = true;
        bool force_transition = false;
        u32 enter_count = 0u;
    };

    void BuildBehaviorTree();
    void BuildBossHfsm();
    [[nodiscard]] EnemySlot* FindSlot(entt::entity entity) noexcept;
    [[nodiscard]] const EnemySlot* FindSlot(entt::entity entity) const noexcept;
    [[nodiscard]] bool UpsertSlot(const EnemyCombatantDesc& desc, bool is_boss);
    u16 PreemptForBossPhase();
    void TickBehaviorTrees(f32 dt_sec);
    usize CollectActiveActions(std::span<BattleAiAction> out_actions);
    static void SyncSlotBlackboard(EnemySlot& slot, const EnemyCombatantDesc& desc);
    static void OnEnterBossState(const sim::StateContext& ctx) noexcept;
    [[nodiscard]] static bool GuardPhaseTwo(const sim::StateContext& ctx) noexcept;
    [[nodiscard]] static bool GuardEnraged(const sim::StateContext& ctx) noexcept;
    [[nodiscard]] static bool GuardDefeated(const sim::StateContext& ctx) noexcept;
    [[nodiscard]] static bool GuardTransitionInterrupt(const sim::StateContext& ctx) noexcept;
    [[nodiscard]] static bool BtConditionEnemyCanAct(const sim::BtContext& ctx);

    sim::TicketCoordinator m_coordinator{};
    sim::BtCallbackTable m_bt_callbacks{};
    sim::BehaviorTree m_enemy_tree{};
    sim::StateMachineDef m_boss_hfsm_def{};
    sim::StateMachine m_boss_hfsm{};
    sim::DeterministicRng m_rng{kDefaultBattleAiSeed, sim::RngMode::Modern};
    std::vector<EnemySlot> m_slots{};
    BossRuntimeContext m_boss_ctx{};
    entt::entity m_boss_entity = entt::null;
    u32 m_boss_ai_id = 0u;
    u8 m_boss_phase_tier = 1u;
    u32 m_phase_preempt_count = 0u;
    u32 m_revoked_count = 0u;
    bool m_pending_boss_preempt = false;
    bool m_boss_signature_pending = false;
    bool m_enabled = true;
};

} // namespace bof3
