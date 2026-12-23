#include <bof3/battle_ai_director.hpp>

#include <algorithm>

namespace bof3 {
namespace {

inline constexpr usize kEnemyBlackboardReserve = 12u;

[[nodiscard]] bool IsBossPhaseState(core::StrID id) noexcept {
    return id == kBossStatePhaseOne || id == kBossStatePhaseTwo || id == kBossStateEnraged;
}

} // namespace

BattleAiDirector::BattleAiDirector() {
    BuildBehaviorTree();
    BuildBossHfsm();
}

void BattleAiDirector::Configure(const DirectorPacingInput& pacing, u64 rng_seed) {
    Reset(rng_seed);
    UpdatePacing(pacing);
}

void BattleAiDirector::Reset(u64 rng_seed) {
    m_coordinator.Reset();
    m_rng.Reseed(rng_seed);
    m_slots.clear();
    m_boss_ctx = {};
    m_boss_entity = entt::null;
    m_boss_ai_id = 0u;
    m_boss_phase_tier = 1u;
    m_phase_preempt_count = 0u;
    m_revoked_count = 0u;
    m_pending_boss_preempt = false;
    m_boss_signature_pending = false;
}

BattleAiDirector::EnemySlot* BattleAiDirector::FindSlot(entt::entity entity) noexcept {
    const auto it = std::ranges::find_if(m_slots, [entity](const EnemySlot& s) { return s.entity == entity; });
    return it != m_slots.end() ? &(*it) : nullptr;
}

const BattleAiDirector::EnemySlot* BattleAiDirector::FindSlot(entt::entity entity) const noexcept {
    const auto it = std::ranges::find_if(m_slots, [entity](const EnemySlot& s) { return s.entity == entity; });
    return it != m_slots.end() ? &(*it) : nullptr;
}

void BattleAiDirector::SyncSlotBlackboard(EnemySlot& slot, const EnemyCombatantDesc& desc) {
    slot.blackboard.SetBool(kBbEnemyCanActKey, desc.alive && !desc.stunned);
    slot.blackboard.SetId(sim::kBbTicketPoolKey, slot.pool_id);
    slot.blackboard.SetF64(sim::kBbTicketBaseScoreKey, static_cast<f64>(desc.base_score));
    slot.blackboard.SetF64(sim::kBbTicketStarvationWeightKey, static_cast<f64>(desc.starvation_weight));
    slot.blackboard.SetI64(sim::kBbTicketPriorityTierKey, static_cast<i64>(desc.priority_tier));
    slot.blackboard.SetBool(sim::kBbTicketPreemptibleKey, desc.preemptible);
}

bool BattleAiDirector::UpsertSlot(const EnemyCombatantDesc& desc, bool is_boss) {
    if (desc.entity == entt::null) return false;
    EnemySlot* slot = FindSlot(desc.entity);
    if (slot == nullptr) {
        EnemySlot created{.entity = desc.entity};
        created.blackboard.Reserve(kEnemyBlackboardReserve);
        if (m_enemy_tree.Valid()) created.bt_instance.Bind(m_enemy_tree);
        m_slots.push_back(std::move(created));
        slot = &m_slots.back();
    }
    slot->role = desc.role;
    slot->pool_id = sim::BuiltinPoolId(RoleToTicketPool(desc.role));
    slot->is_boss = is_boss;
    slot->alive = desc.alive;
    slot->stunned = desc.stunned;
    SyncSlotBlackboard(*slot, desc);
    sim::ClearTicketHandle(slot->blackboard);
    return true;
}

bool BattleAiDirector::RegisterEnemy(const EnemyCombatantDesc& desc) {
    return UpsertSlot(desc, desc.is_boss);
}

bool BattleAiDirector::RegisterBoss(const EnemyCombatantDesc& desc) {
    EnemyCombatantDesc boss = desc;
    boss.is_boss = true;
    boss.role = EnemyAiRole::Boss;
    boss.priority_tier = std::max(boss.priority_tier, kBossSignaturePriorityTier);
    boss.base_score = std::max(boss.base_score, kBossSignatureBaseScore);
    boss.preemptible = false;
    if (!UpsertSlot(boss, true)) return false;
    m_boss_entity = boss.entity;
    m_boss_ai_id = boss.boss_ai_id;
    m_boss_ctx = {.hp_ratio = boss.hp_ratio, .target_phase_tier = 1u, .alive = boss.alive};
    m_boss_phase_tier = 1u;
    if (m_boss_hfsm_def.Valid()) m_boss_hfsm.Bind(m_boss_hfsm_def, m_boss_entity, &m_boss_ctx);
    return true;
}

void BattleAiDirector::UpdatePacing(const DirectorPacingInput& pacing) {
    m_coordinator.SetDirector(EvaluateDirectorIntensity(pacing));
}

u16 BattleAiDirector::PreemptForBossPhase() {
    u16 revoked = 0u;
    for (EnemySlot& slot : m_slots) {
        if (slot.is_boss) continue;
        const auto active = m_coordinator.FindActiveLease(slot.entity, slot.pool_id);
        const auto lease = active.has_value() ? m_coordinator.GetLease(*active) : std::nullopt;
        if (lease.has_value() && lease->preemptible) {
            revoked = static_cast<u16>(revoked + m_coordinator.RevokeEntity(slot.entity));
            sim::ClearTicketHandle(slot.blackboard);
        }
    }
    m_revoked_count += revoked;
    return revoked;
}

void BattleAiDirector::UpdateBossHpRatio(f64 hp_ratio) {
    if (!m_enabled || m_boss_entity == entt::null) return;
    m_boss_ctx.hp_ratio = std::clamp(hp_ratio, 0.0, 1.0);
    const BossPhaseHint hint = BossRules::EvaluatePhaseHint(m_boss_ai_id, m_boss_ctx.hp_ratio);
    if (hint.phase_tier <= m_boss_phase_tier) return;
    m_boss_phase_tier = hint.phase_tier;
    m_boss_ctx.target_phase_tier = hint.phase_tier;
    m_boss_ctx.force_transition = true;
    if (m_boss_hfsm.Bound() && IsBossPhaseState(m_boss_hfsm.ActiveStateId()) &&
        m_boss_hfsm.RequestInterrupt(kBossInterruptPhaseShift, &m_boss_ctx, 0.0f)) {
        ++m_phase_preempt_count;
        m_pending_boss_preempt = true;
        m_boss_signature_pending = hint.allow_signature;
        (void)PreemptForBossPhase();
    }
    m_boss_ctx.force_transition = false;
}

u16 BattleAiDirector::SetEntityStunned(entt::entity entity, bool stunned) {
    EnemySlot* slot = FindSlot(entity);
    if (slot == nullptr) return 0u;
    slot->stunned = stunned;
    slot->blackboard.SetBool(kBbEnemyCanActKey, slot->alive && !slot->stunned);
    if (!stunned) return 0u;
    const u16 revoked = m_coordinator.RevokeEntity(entity);
    m_revoked_count += revoked;
    sim::ClearTicketHandle(slot->blackboard);
    return revoked;
}

u16 BattleAiDirector::SetEntityDefeated(entt::entity entity) {
    EnemySlot* slot = FindSlot(entity);
    if (slot == nullptr) return 0u;
    slot->alive = false;
    slot->blackboard.SetBool(kBbEnemyCanActKey, false);
    const u16 revoked = m_coordinator.RevokeEntity(entity);
    m_revoked_count += revoked;
    sim::ClearTicketHandle(slot->blackboard);
    if (entity == m_boss_entity) {
        m_boss_ctx.alive = false;
        if (m_boss_hfsm.Bound()) m_boss_hfsm.Update(0.0f, &m_boss_ctx);
    }
    return revoked;
}

void BattleAiDirector::TickBehaviorTrees(f32 dt_sec) {
    sim::BtTicketBridge bridge{.coordinator = &m_coordinator};
    for (EnemySlot& slot : m_slots) {
        if (!slot.alive || slot.stunned || !m_enemy_tree.Valid()) continue;
        bridge.default_pool = slot.pool_id;
        sim::BtContext ctx{slot.entity, &slot.blackboard, &m_rng, dt_sec, &bridge};
        (void)m_enemy_tree.Tick(slot.bt_instance, ctx);
    }
    if (m_boss_signature_pending && m_boss_entity != entt::null) {
        (void)m_coordinator.SubmitBid({m_boss_entity, sim::BuiltinPoolId(sim::BuiltinTicketPool::BossSignature),
                                       kBossSignatureBaseScore, kDefaultEnemyStarvationWeight, 0.0f, -1.0f,
                                       kBossSignaturePriorityTier, false});
    }
}

usize BattleAiDirector::CollectActiveActions(std::span<BattleAiAction> out_actions) {
    usize count = 0u;
    const auto sig_pool = sim::BuiltinPoolId(sim::BuiltinTicketPool::BossSignature);
    for (EnemySlot& slot : m_slots) {
        if (!slot.alive || slot.stunned) continue;
        const auto active = m_coordinator.FindActiveLease(slot.entity, slot.pool_id);
        if (!active.has_value()) continue;
        sim::WriteTicketHandle(slot.blackboard, *active);
        if (count < out_actions.size()) {
            const bool is_sig = slot.is_boss && slot.pool_id == sig_pool;
            out_actions[count] = {slot.entity, slot.pool_id, *active, is_sig, slot.is_boss && m_pending_boss_preempt};
        }
        ++count;
    }
    return count;
}

usize BattleAiDirector::TickInto(f32 dt_sec, std::span<BattleAiAction> out_actions) {
    if (!m_enabled) return 0u;
    m_coordinator.Tick(dt_sec);
    if (m_boss_hfsm.Bound()) m_boss_hfsm.Update(dt_sec, &m_boss_ctx);
    TickBehaviorTrees(dt_sec);
    (void)m_coordinator.ResolveBids();
    const usize count = CollectActiveActions(out_actions);
    m_pending_boss_preempt = false;
    m_boss_signature_pending = false;
    return count;
}

std::vector<BattleAiAction> BattleAiDirector::Tick(f32 dt_sec) {
    if (!m_enabled) return {};
    std::vector<BattleAiAction> actions(m_slots.size());
    actions.resize(std::min(TickInto(dt_sec, actions), actions.size()));
    return actions;
}

u16 BattleAiDirector::EffectiveCapacity(sim::BuiltinTicketPool pool) const noexcept {
    return m_coordinator.EffectiveCapacity(sim::BuiltinPoolId(pool));
}

u16 BattleAiDirector::ActiveLeaseCount(sim::BuiltinTicketPool pool) const noexcept {
    return m_coordinator.ActiveLeaseCount(sim::BuiltinPoolId(pool));
}

void BattleAiDirector::CaptureSnapshot(sim::TicketSnapshot& out_snapshot) const noexcept {
    m_coordinator.CaptureSnapshot(out_snapshot);
}

} // namespace bof3
