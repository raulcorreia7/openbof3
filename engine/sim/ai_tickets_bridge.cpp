#include <engine/sim/ai_tickets.hpp>

#include <algorithm>

namespace sim {
namespace {

inline constexpr i64 kMaxPriorityTier = 255;
inline constexpr u64 kStatsHashMix = 0x9E3779B97F4A7C15ULL;
inline constexpr u32 kStatsHashShift = 32u;

[[nodiscard]] usize StatsHashBucket(entt::entity entity, TicketPoolId pool_id) noexcept {
    u64 h = (static_cast<u64>(entt::to_integral(entity)) * kStatsHashMix) ^ pool_id.hash;
    h ^= (h >> kStatsHashShift);
    return static_cast<usize>(h & (kTicketStatsHashSize - 1u));
}

[[nodiscard]] TicketPoolId ResolveBridgePool(const BtContext& ctx, const BtTicketBridge& bridge) noexcept {
    if (ctx.blackboard != nullptr) {
        if (const auto id = ctx.blackboard->GetId(kBbTicketPoolKey); id.has_value() && !id->empty()) return *id;
    }
    return bridge.default_pool;
}

} // namespace

bool TicketArbiter::IsLeaseActive(TicketHandle handle) const noexcept {
    return handle.Valid() && handle.slot < kMaxTicketLeases && m_leases[handle.slot].active &&
           m_leases[handle.slot].handle == handle;
}

Opt<TicketHandle> TicketArbiter::FindActiveLease(entt::entity entity, TicketPoolId pool_id) const noexcept {
    const auto idx = FindStatsIndex(entity, pool_id);
    if (!idx.has_value()) return std::nullopt;
    const u16 slot = m_stats[*idx].active_lease_slot;
    if (slot == kInvalidTicketSlot || !m_leases[slot].active) return std::nullopt;
    return m_leases[slot].handle;
}

Opt<TicketLease> TicketArbiter::GetLease(TicketHandle handle) const noexcept {
    return IsLeaseActive(handle) ? Opt<TicketLease>{m_leases[handle.slot]} : std::nullopt;
}

bool TicketArbiter::HasActiveLease(entt::entity entity, TicketPoolId pool_id) const noexcept {
    const auto idx = FindStatsIndex(entity, pool_id);
    return idx.has_value() && m_stats[*idx].active_lease_slot != kInvalidTicketSlot;
}

u16 TicketArbiter::ActiveLeaseCount(TicketPoolId pool_id) const noexcept {
    const auto idx = FindPoolIndex(pool_id);
    return idx.has_value() ? m_pools[*idx].active_count : 0u;
}

u16 TicketArbiter::TotalActiveLeaseCount() const noexcept {
    u16 total = 0u;
    for (u16 p = 0u; p < m_pool_count; ++p) total = static_cast<u16>(total + m_pools[p].active_count);
    return total;
}

f32 TicketArbiter::GlobalCooldownRemaining(TicketPoolId pool_id) const noexcept {
    const auto idx = FindPoolIndex(pool_id);
    return idx.has_value() ? m_pools[*idx].global_cooldown_remaining_sec : 0.0f;
}

f32 TicketArbiter::EntityCooldownRemaining(entt::entity entity, TicketPoolId pool_id) const noexcept {
    const auto idx = FindStatsIndex(entity, pool_id);
    return idx.has_value() ? m_stats[*idx].cooldown_remaining_sec : 0.0f;
}

f32 TicketArbiter::TimeSinceLastAward(entt::entity entity, TicketPoolId pool_id) const noexcept {
    const auto idx = FindStatsIndex(entity, pool_id);
    return idx.has_value() ? m_stats[*idx].time_since_last_award_sec : 0.0f;
}

Opt<u16> TicketArbiter::FindPoolIndex(TicketPoolId pool_id) const noexcept {
    for (u16 i = 0u; i < m_pool_count; ++i) {
        if (m_pools[i].registered && m_pools[i].config.pool_id == pool_id) return i;
    }
    return std::nullopt;
}

void TicketArbiter::InsertStatsHash(u16 stats_index) noexcept {
    const EntityPoolStats& st = m_stats[stats_index];
    usize bucket = StatsHashBucket(st.entity, st.pool_id);
    while (m_stats_hash[bucket] != kInvalidTicketSlot) {
        bucket = (bucket + 1u) & (kTicketStatsHashSize - 1u);
    }
    m_stats_hash[bucket] = stats_index;
}

void TicketArbiter::RebuildStatsHash() noexcept {
    m_stats_hash.fill(kInvalidTicketSlot);
    for (u16 i = 0u; i < m_stats_high_water; ++i) {
        if (m_stats[i].active) InsertStatsHash(i);
    }
}

Opt<u16> TicketArbiter::FindStatsIndex(entt::entity entity, TicketPoolId pool_id) const noexcept {
    usize bucket = StatsHashBucket(entity, pool_id);
    for (usize probes = 0u; probes < kTicketStatsHashSize; ++probes) {
        const u16 idx = m_stats_hash[bucket];
        if (idx == kInvalidTicketSlot) return std::nullopt;
        const EntityPoolStats& st = m_stats[idx];
        if (st.active && st.entity == entity && st.pool_id == pool_id) return idx;
        bucket = (bucket + 1u) & (kTicketStatsHashSize - 1u);
    }
    return std::nullopt;
}

u16 TicketArbiter::EnsureStatsIndex(entt::entity entity, TicketPoolId pool_id) noexcept {
    if (const auto existing = FindStatsIndex(entity, pool_id); existing.has_value()) return *existing;
    if (m_stats_high_water < kMaxTicketStatsEntries) {
        const u16 slot = m_stats_high_water++;
        m_stats[slot] = EntityPoolStats{.entity = entity, .pool_id = pool_id, .active = true};
        InsertStatsHash(slot);
        return slot;
    }
    u16 victim = kInvalidTicketSlot;
    for (u16 i = 0u; i < kMaxTicketStatsEntries; ++i) {
        if (m_stats[i].active_lease_slot != kInvalidTicketSlot) continue;
        if (victim == kInvalidTicketSlot ||
            m_stats[i].cooldown_remaining_sec <= m_stats[victim].cooldown_remaining_sec) {
            victim = i;
        }
    }
    if (victim == kInvalidTicketSlot) victim = 0u;
    m_stats[victim] = EntityPoolStats{.entity = entity, .pool_id = pool_id, .active = true};
    RebuildStatsHash();
    return victim;
}

u16 TicketArbiter::FindFreeLeaseSlot(u16 start_slot) const noexcept {
    for (u16 i = start_slot; i < kMaxTicketLeases; ++i) {
        if (!m_leases[i].active) return i;
    }
    return kInvalidTicketSlot;
}

Opt<u16> TicketArbiter::FindPreemptionVictim(TicketPoolId pool_id, u8 challenger_tier) const noexcept {
    u16 victim = kInvalidTicketSlot;
    for (u16 i = 0u; i < m_lease_high_water; ++i) {
        const TicketLease& lease = m_leases[i];
        if (!lease.active || lease.pool_id != pool_id || !lease.preemptible || challenger_tier <= lease.priority_tier) {
            continue;
        }
        if (victim == kInvalidTicketSlot) {
            victim = i;
            continue;
        }
        const TicketLease& cur = m_leases[victim];
        const bool weaker_tier = lease.priority_tier < cur.priority_tier;
        const bool weaker_score = lease.priority_tier == cur.priority_tier && lease.awarded_score < cur.awarded_score;
        const bool higher_id = lease.priority_tier == cur.priority_tier && lease.awarded_score == cur.awarded_score &&
                               entt::to_integral(lease.entity) > entt::to_integral(cur.entity);
        if (weaker_tier || weaker_score || higher_id) victim = i;
    }
    return victim == kInvalidTicketSlot ? std::nullopt : Opt<u16>{victim};
}

void TicketArbiter::DeactivateLease(u16 slot, TicketEventKind kind, bool start_cooldowns,
                                    f32 elapsed_after_expiry) noexcept {
    TicketLease& lease = m_leases[slot];
    if (!lease.active) return;
    RecordEvent(kind, lease);
    const f32 elapsed = std::max(0.0f, elapsed_after_expiry);
    if (const auto p_idx = FindPoolIndex(lease.pool_id); p_idx.has_value()) {
        PoolState& pool = m_pools[*p_idx];
        if (pool.active_count > 0u) --pool.active_count;
        if (start_cooldowns && pool.config.global_release_cooldown_sec > 0.0f) {
            const f32 cd = std::max(0.0f, pool.config.global_release_cooldown_sec - elapsed);
            pool.global_cooldown_remaining_sec = std::max(pool.global_cooldown_remaining_sec, cd);
        }
    }
    Opt<u16> stats_idx{};
    if (lease.stats_slot < m_stats_high_water && m_stats[lease.stats_slot].active &&
        m_stats[lease.stats_slot].entity == lease.entity && m_stats[lease.stats_slot].pool_id == lease.pool_id) {
        stats_idx = lease.stats_slot;
    } else {
        stats_idx = FindStatsIndex(lease.entity, lease.pool_id);
    }
    if (stats_idx.has_value() && m_stats[*stats_idx].active_lease_slot == slot) {
        m_stats[*stats_idx].active_lease_slot = kInvalidTicketSlot;
    }
    if (start_cooldowns && lease.per_entity_cooldown_sec > 0.0f) {
        const u16 s_idx = stats_idx.has_value() ? *stats_idx : EnsureStatsIndex(lease.entity, lease.pool_id);
        const f32 cd = std::max(0.0f, lease.per_entity_cooldown_sec - elapsed);
        m_stats[s_idx].cooldown_remaining_sec = std::max(m_stats[s_idx].cooldown_remaining_sec, cd);
    }
    lease.active = false;
}

TicketHandle TicketArbiter::ActivateLease(u16 slot, u16 pool_index, u16 stats_index,
                                          const PendingBid& pending) noexcept {
    PoolState& pool = m_pools[pool_index];
    const u32 gen = m_next_generation == 0u ? 1u : m_next_generation;
    m_next_generation = (gen + 1u == 0u) ? 1u : (gen + 1u);
    const f32 ttl =
        pending.bid.requested_ttl_sec > 0.0f ? pending.bid.requested_ttl_sec : pool.config.default_lease_ttl_sec;
    const f32 entity_cd = pending.bid.per_entity_cooldown_sec >= 0.0f ? pending.bid.per_entity_cooldown_sec
                                                                      : pool.config.default_per_entity_cooldown_sec;
    const TicketHandle handle{.generation = gen, .slot = slot};
    m_leases[slot] = TicketLease{
        .handle = handle,
        .entity = pending.bid.entity,
        .pool_id = pool.config.pool_id,
        .remaining_ttl_sec = ttl,
        .total_ttl_sec = ttl,
        .awarded_score = pending.computed_score,
        .per_entity_cooldown_sec = entity_cd,
        .stats_slot = stats_index,
        .priority_tier = pending.bid.priority_tier,
        .preemptible = pending.bid.preemptible,
        .active = true,
    };
    if (slot >= m_lease_high_water) m_lease_high_water = static_cast<u16>(slot + 1u);
    ++pool.active_count;
    m_stats[stats_index].time_since_last_award_sec = 0.0f;
    m_stats[stats_index].active_lease_slot = slot;
    RecordEvent(TicketEventKind::Awarded, m_leases[slot]);
    return handle;
}

void TicketArbiter::RecordEvent(TicketEventKind kind, const TicketLease& lease) noexcept {
    m_trace[m_trace_head] = TicketTraceEvent{
        .kind = kind,
        .pool_id = lease.pool_id,
        .entity = lease.entity,
        .generation = lease.handle.generation,
        .score = lease.awarded_score,
        .priority_tier = lease.priority_tier,
    };
    m_trace_head = static_cast<u16>((m_trace_head + 1u) % kMaxTicketTraceEvents);
    if (m_trace_count < kMaxTicketTraceEvents) ++m_trace_count;
}

void TicketArbiter::CaptureSnapshot(TicketSnapshot& out_snapshot) const noexcept {
    out_snapshot.director = m_director;
    out_snapshot.sim_time_sec = m_sim_time_sec;
    out_snapshot.pool_count = m_pool_count;
    for (u16 p = 0u; p < m_pool_count; ++p) {
        u16 pending = 0u;
        for (const auto& b : m_bids) {
            if (b.active && b.bid.pool_id == m_pools[p].config.pool_id) ++pending;
        }
        out_snapshot.pools[p] = TicketPoolSnapshot{
            .pool_id = m_pools[p].config.pool_id,
            .effective_capacity = ScalePoolCapacity(m_pools[p].config, m_director),
            .active_count = m_pools[p].active_count,
            .pending_bid_count = pending,
            .global_cooldown_remaining_sec = m_pools[p].global_cooldown_remaining_sec,
        };
    }
    u16 active_leases = 0u;
    for (const auto& lease : m_leases) {
        if (lease.active && active_leases < kMaxTicketLeases) out_snapshot.active_leases[active_leases++] = lease;
    }
    out_snapshot.active_lease_count = active_leases;
    out_snapshot.trace_count = m_trace_count;
    const usize start = (m_trace_head + kMaxTicketTraceEvents - m_trace_count) % kMaxTicketTraceEvents;
    for (u16 i = 0u; i < m_trace_count; ++i) {
        out_snapshot.recent_events[i] = m_trace[(start + i) % kMaxTicketTraceEvents];
    }
}

void WriteTicketHandle(Blackboard& bb, TicketHandle handle) {
    bb.SetI64(kBbTicketSlotKey, static_cast<i64>(handle.slot));
    bb.SetI64(kBbTicketGenKey, static_cast<i64>(handle.generation));
}

TicketHandle ReadTicketHandle(const Blackboard& bb) noexcept {
    const auto slot = bb.GetI64(kBbTicketSlotKey);
    const auto gen = bb.GetI64(kBbTicketGenKey);
    if (!slot.has_value() || !gen.has_value() || *slot < 0 || *gen <= 0) return TicketHandle{};
    return TicketHandle{.generation = static_cast<u32>(*gen), .slot = static_cast<u16>(*slot)};
}

void ClearTicketHandle(Blackboard& bb) noexcept {
    bb.SetI64(kBbTicketSlotKey, static_cast<i64>(kInvalidTicketSlot));
    bb.SetI64(kBbTicketGenKey, 0);
}

bool BtConditionHasTicket(const BtContext& ctx) {
    const auto* bridge = static_cast<const BtTicketBridge*>(ctx.user_data);
    if (bridge == nullptr || bridge->arbiter == nullptr || ctx.entity == entt::null) return false;
    const TicketPoolId pool_id = ResolveBridgePool(ctx, *bridge);
    if (ctx.blackboard != nullptr) {
        const TicketHandle h = ReadTicketHandle(*ctx.blackboard);
        if (bridge->arbiter->IsLeaseActive(h)) return true;
    }
    const auto active = bridge->arbiter->FindActiveLease(ctx.entity, pool_id);
    if (active.has_value() && ctx.blackboard != nullptr) WriteTicketHandle(*ctx.blackboard, *active);
    return active.has_value();
}

BtStatus BtActionBidTicket(BtContext& ctx) {
    const auto* bridge = static_cast<const BtTicketBridge*>(ctx.user_data);
    if (bridge == nullptr || bridge->arbiter == nullptr || ctx.entity == entt::null) return BtStatus::Failure;
    TicketBid bid{.entity = ctx.entity, .pool_id = ResolveBridgePool(ctx, *bridge)};
    if (ctx.blackboard != nullptr) {
        bid.base_score = static_cast<f32>(ctx.blackboard->GetF64(kBbTicketBaseScoreKey).value_or(0.0));
        bid.starvation_weight = static_cast<f32>(
            ctx.blackboard->GetF64(kBbTicketStarvationWeightKey).value_or(static_cast<f64>(kDefaultStarvationWeight)));
        bid.requested_ttl_sec = static_cast<f32>(ctx.blackboard->GetF64(kBbTicketTtlKey).value_or(0.0));
        bid.priority_tier = static_cast<u8>(
            std::clamp<i64>(ctx.blackboard->GetI64(kBbTicketPriorityTierKey).value_or(0), 0, kMaxPriorityTier));
        bid.preemptible = ctx.blackboard->GetBool(kBbTicketPreemptibleKey).value_or(true);
    }
    return bridge->arbiter->SubmitBid(bid) ? BtStatus::Success : BtStatus::Failure;
}

BtStatus BtActionAcquireOrWaitTicket(BtContext& ctx) {
    if (BtConditionHasTicket(ctx)) return BtStatus::Success;
    return BtActionBidTicket(ctx) == BtStatus::Success ? BtStatus::Running : BtStatus::Failure;
}

BtStatus BtActionReleaseTicket(BtContext& ctx) {
    const auto* bridge = static_cast<const BtTicketBridge*>(ctx.user_data);
    if (bridge == nullptr || bridge->arbiter == nullptr || ctx.blackboard == nullptr) return BtStatus::Failure;
    const TicketHandle handle = ReadTicketHandle(*ctx.blackboard);
    const bool released = bridge->arbiter->Release(handle);
    ClearTicketHandle(*ctx.blackboard);
    return released ? BtStatus::Success : BtStatus::Failure;
}

void RegisterTicketBtCallbacks(BtCallbackTable& callbacks) {
    callbacks.RegisterCondition(kBtCondHasTicketId, &BtConditionHasTicket);
    callbacks.RegisterAction(kBtActBidTicketId, &BtActionBidTicket);
    callbacks.RegisterAction(kBtActAcquireOrWaitTicketId, &BtActionAcquireOrWaitTicket);
    callbacks.RegisterAction(kBtActReleaseTicketId, &BtActionReleaseTicket);
}

} // namespace sim
