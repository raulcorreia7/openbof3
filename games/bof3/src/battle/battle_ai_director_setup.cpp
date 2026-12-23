#include <bof3/battle_ai_director.hpp>

#include <algorithm>
#include <cmath>

namespace bof3 {
namespace {

inline constexpr core::StrID kBtCondEnemyCanActId{"bof3_enemy_can_act"};
inline constexpr f32 kWhelpIntensityFloor = 0.45f;
inline constexpr f32 kStandardBaseIntensity = 1.0f;
inline constexpr f32 kBroodIntensityStep = 0.045f;
inline constexpr f32 kBroodPressureStep = 0.04f;
inline constexpr f32 kWhelpIntensityStep = 0.08f;
inline constexpr f32 kWhelpPressureStep = 0.05f;
inline constexpr f32 kLowPartyHpThreshold = 0.35f;
inline constexpr f32 kHighPartyHpThreshold = 0.85f;
inline constexpr f32 kPeakCycleSec = 18.0f;
inline constexpr f32 kPeakWindowStartSec = 6.0f;
inline constexpr f32 kPeakWindowEndSec = 13.0f;
inline constexpr f32 kRelaxPressureScale = 0.72f;
inline constexpr f32 kPeakPressureBoost = 0.25f;
inline constexpr f32 kBossEnragedIntensityBoost = 0.20f;
inline constexpr f32 kMinPressure = 0.35f;
inline constexpr f32 kBossTransitionDurationSec = 0.35f;
inline constexpr f64 kPhaseTwoHpRatio = 0.65;
inline constexpr f64 kEnragedHpRatio = 0.30;
inline constexpr i32 kPriorityDefeated = 200;
inline constexpr i32 kPriorityPhaseTransition = 100;
inline constexpr i32 kPriorityEnraged = 20;
inline constexpr i32 kPriorityPhaseTwo = 10;

} // namespace

sim::BuiltinTicketPool RoleToTicketPool(EnemyAiRole role) noexcept {
    switch (role) {
    case EnemyAiRole::Ranged:
        return sim::BuiltinTicketPool::RangedAttack;
    case EnemyAiRole::AoE:
        return sim::BuiltinTicketPool::HeavyAoE;
    case EnemyAiRole::Support:
        return sim::BuiltinTicketPool::HealSupport;
    case EnemyAiRole::Debuff:
        return sim::BuiltinTicketPool::DebuffControl;
    case EnemyAiRole::Boss:
        return sim::BuiltinTicketPool::BossSignature;
    case EnemyAiRole::Melee:
        return sim::BuiltinTicketPool::MeleeAttack;
    }
    return sim::BuiltinTicketPool::MeleeAttack;
}

sim::DirectorIntensity EvaluateDirectorIntensity(const DirectorPacingInput& input) noexcept {
    const auto profile =
        systems::EvalDragonTrialProfile(input.dragon_trial_tier, input.party_avg_level, input.max_level);
    const f32 hp = std::clamp(input.party_hp_ratio, 0.0f, 1.0f);
    f32 intensity = kStandardBaseIntensity;
    f32 pressure = sim::kDefaultDirectorPressure;
    if (profile.tier > systems::kDragonTrialNeutral) {
        const auto t = static_cast<f32>(profile.tier);
        intensity = (kStandardBaseIntensity + (t * kBroodIntensityStep)) * static_cast<f32>(profile.progression_mul);
        pressure = sim::kDefaultDirectorPressure + (t * kBroodPressureStep);
    } else if (profile.tier < systems::kDragonTrialNeutral) {
        const auto u = static_cast<f32>(-profile.tier);
        intensity = std::max(kWhelpIntensityFloor, kStandardBaseIntensity - (u * kWhelpIntensityStep));
        pressure = std::max(kMinPressure, sim::kDefaultDirectorPressure - (u * kWhelpPressureStep));
    }
    if (input.boss_enraged) {
        intensity += kBossEnragedIntensityBoost;
        pressure += kPeakPressureBoost;
    }
    const f32 cycle_pos = std::fmod(std::max(0.0f, input.elapsed_sec), kPeakCycleSec);
    sim::DirectorPhase phase = sim::DirectorPhase::BuildUp;
    if (hp < kLowPartyHpThreshold && !input.boss_enraged) {
        phase = sim::DirectorPhase::Relax;
        pressure *= kRelaxPressureScale;
    } else if (input.boss_enraged ||
               (hp >= kHighPartyHpThreshold && cycle_pos >= kPeakWindowStartSec && cycle_pos <= kPeakWindowEndSec)) {
        phase = sim::DirectorPhase::Peak;
        pressure += kPeakPressureBoost;
    } else if (profile.tier < systems::kDragonTrialNeutral && cycle_pos > kPeakWindowEndSec) {
        phase = sim::DirectorPhase::Relax;
    }
    return {phase, std::clamp(intensity, sim::kMinDirectorIntensity, sim::kMaxDirectorIntensity),
            std::clamp(pressure, kMinPressure, sim::kMaxDirectorIntensity), cycle_pos};
}

void BattleAiDirector::BuildBehaviorTree() {
    sim::RegisterTicketBtCallbacks(m_bt_callbacks);
    m_bt_callbacks.RegisterCondition(kBtCondEnemyCanActId, &BattleAiDirector::BtConditionEnemyCanAct);
    sim::BtNodeDesc root{.type = sim::BtNodeType::Sequence, .name = "bof3_enemy_ai"};
    root.children.push_back({.type = sim::BtNodeType::Condition, .name = "can_act", .callback = "bof3_enemy_can_act"});
    root.children.push_back(
        {.type = sim::BtNodeType::Action, .name = "acquire_ticket", .callback = "ticket_acquire_or_wait"});
    if (auto built = sim::BehaviorTree::Build(root, m_bt_callbacks); built.has_value()) {
        m_enemy_tree = std::move(*built);
    }
}

void BattleAiDirector::BuildBossHfsm() {
    sim::StateMachineBuilder b;
    auto* enter = &BattleAiDirector::OnEnterBossState;
    b.AddState({kBossStateCombatRoot, {}, kBossStatePhaseOne, 0.0f, true})
        .AddState({kBossStatePhaseOne, kBossStateCombatRoot, {}, 0.0f, true, enter})
        .AddState({kBossStatePhaseTwo, kBossStateCombatRoot, {}, 0.0f, true, enter})
        .AddState({kBossStateEnraged, kBossStateCombatRoot, {}, 0.0f, true, enter})
        .AddState({kBossStateTransition, kBossStateCombatRoot, {}, kBossTransitionDurationSec, false, enter})
        .AddState({kBossStateDefeated, {}, {}, 0.0f, false, enter})
        .SetInitialState(kBossStateCombatRoot)
        .AddTransition({{}, kBossStateDefeated, kPriorityDefeated, 0.0f, false, {}, &GuardDefeated})
        .AddTransition({kBossStateCombatRoot, kBossStateTransition, kPriorityPhaseTransition, 0.0f, true,
                        kBossInterruptPhaseShift, &GuardTransitionInterrupt})
        .AddTransition({kBossStateTransition, kBossStateEnraged, kPriorityEnraged, 0.0f, false, {}, &GuardEnraged})
        .AddTransition({kBossStateTransition, kBossStatePhaseTwo, kPriorityPhaseTwo, 0.0f, false, {}, &GuardPhaseTwo})
        .AddTransition({kBossStatePhaseOne, kBossStatePhaseTwo, kPriorityPhaseTwo, 0.0f, false, {}, &GuardPhaseTwo})
        .AddTransition({kBossStatePhaseTwo, kBossStateEnraged, kPriorityEnraged, 0.0f, false, {}, &GuardEnraged});
    if (auto built = b.Build(); built.has_value()) m_boss_hfsm_def = std::move(*built);
}

void BattleAiDirector::OnEnterBossState(const sim::StateContext& ctx) noexcept {
    if (auto* boss = static_cast<BossRuntimeContext*>(ctx.user_data); boss != nullptr) ++boss->enter_count;
}

bool BattleAiDirector::GuardPhaseTwo(const sim::StateContext& ctx) noexcept {
    const auto* b = static_cast<const BossRuntimeContext*>(ctx.user_data);
    return b != nullptr && b->alive && b->hp_ratio < kPhaseTwoHpRatio && b->hp_ratio >= kEnragedHpRatio;
}

bool BattleAiDirector::GuardEnraged(const sim::StateContext& ctx) noexcept {
    const auto* b = static_cast<const BossRuntimeContext*>(ctx.user_data);
    return b != nullptr && b->alive && b->hp_ratio < kEnragedHpRatio;
}

bool BattleAiDirector::GuardDefeated(const sim::StateContext& ctx) noexcept {
    const auto* b = static_cast<const BossRuntimeContext*>(ctx.user_data);
    return b != nullptr && !b->alive;
}

bool BattleAiDirector::GuardTransitionInterrupt(const sim::StateContext& ctx) noexcept {
    const auto* b = static_cast<const BossRuntimeContext*>(ctx.user_data);
    return b != nullptr && b->alive && b->force_transition;
}

bool BattleAiDirector::BtConditionEnemyCanAct(const sim::BtContext& ctx) {
    return ctx.blackboard != nullptr && ctx.blackboard->GetBool(kBbEnemyCanActKey).value_or(false);
}

} // namespace bof3
