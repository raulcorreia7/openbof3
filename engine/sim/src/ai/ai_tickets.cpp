#include <engine/sim/ai_tickets.hpp>

#include <algorithm>

namespace sim {
namespace {

[[nodiscard]] bool BidComesBefore(const TicketBid& a, f32 score_a, u16 order_a, const TicketBid& b, f32 score_b,
                                  u16 order_b) noexcept {
    if (a.priority_tier != b.priority_tier) return a.priority_tier > b.priority_tier;
    if (score_a > score_b) return true;
    if (score_b > score_a) return false;
    const auto id_a = entt::to_integral(a.entity);
    const auto id_b = entt::to_integral(b.entity);
    if (id_a != id_b) return id_a < id_b;
    return order_a < order_b;
}

} // namespace

TicketCoordinator::TicketCoordinator() noexcept {
    Reset();
}

void TicketCoordinator::Reset() noexcept {
    m_pools.fill(PoolState{});
    m_bids.fill(PendingBid{});
    m_leases.fill(TicketLease{});
    m_stats.fill(EntityPoolStats{});
    m_trace.fill(TicketTraceEvent{});
    m_director = DirectorIntensity{};
    m_sim_time_sec = 0.0f;
    m_next_generation = 1u;
    m_pool_count = 0u;
    m_bid_count = 0u;
    m_trace_head = 0u;
    m_trace_count = 0u;
    for (usize i = 0u; i < kBuiltinTicketPoolCount; ++i) {
        (void)RegisterPool(static_cast<BuiltinTicketPool>(i));
    }
}

void TicketCoordinator::ClearBids() noexcept {
    m_bids.fill(PendingBid{});
    m_bid_count = 0u;
}

void TicketCoordinator::ClearTrace() noexcept {
    m_trace_head = 0u;
    m_trace_count = 0u;
}

bool TicketCoordinator::RegisterPool(const TicketPoolConfig& config) noexcept {
    if (config.pool_id.empty()) return false;
    TicketPoolConfig sanitized = config;
    if (sanitized.min_capacity > sanitized.max_capacity) std::swap(sanitized.min_capacity, sanitized.max_capacity);
    sanitized.base_capacity = std::clamp(sanitized.base_capacity, sanitized.min_capacity, sanitized.max_capacity);
    sanitized.global_release_cooldown_sec = std::max(0.0f, sanitized.global_release_cooldown_sec);
    sanitized.default_per_entity_cooldown_sec = std::max(0.0f, sanitized.default_per_entity_cooldown_sec);
    sanitized.default_lease_ttl_sec = std::max(0.0f, sanitized.default_lease_ttl_sec);
    if (const auto idx = FindPoolIndex(sanitized.pool_id); idx.has_value()) {
        m_pools[*idx].config = sanitized;
        return true;
    }
    if (m_pool_count >= kMaxTicketPools) return false;
    m_pools[m_pool_count++] = PoolState{.config = sanitized, .registered = true};
    return true;
}

bool TicketCoordinator::RegisterPool(BuiltinTicketPool pool) noexcept {
    return RegisterPool(DefaultPoolConfig(pool));
}

Opt<TicketPoolConfig> TicketCoordinator::FindPoolConfig(TicketPoolId pool_id) const noexcept {
    const auto idx = FindPoolIndex(pool_id);
    return idx.has_value() ? Opt<TicketPoolConfig>{m_pools[*idx].config} : std::nullopt;
}

void TicketCoordinator::SetDirector(const DirectorIntensity& director) noexcept {
    m_director.phase = director.phase;
    m_director.intensity = std::clamp(director.intensity, kMinDirectorIntensity, kMaxDirectorIntensity);
    m_director.pressure = std::clamp(director.pressure, kMinDirectorIntensity, kMaxDirectorIntensity);
    m_director.phase_elapsed_sec = std::max(0.0f, director.phase_elapsed_sec);
}

void TicketCoordinator::SetDirectorState(DirectorPhase phase, f32 intensity, f32 pressure) noexcept {
    const bool phase_changed = phase != m_director.phase;
    m_director.phase = phase;
    m_director.intensity = std::clamp(intensity, kMinDirectorIntensity, kMaxDirectorIntensity);
    m_director.pressure = std::clamp(pressure, kMinDirectorIntensity, kMaxDirectorIntensity);
    if (phase_changed) m_director.phase_elapsed_sec = 0.0f;
}

u16 TicketCoordinator::EffectiveCapacity(TicketPoolId pool_id) const noexcept {
    const auto idx = FindPoolIndex(pool_id);
    return idx.has_value() ? ScalePoolCapacity(m_pools[*idx].config, m_director) : 0u;
}

bool TicketCoordinator::SubmitBid(const TicketBid& bid) noexcept {
    if (bid.entity == entt::null || !FindPoolIndex(bid.pool_id).has_value()) return false;
    if (HasActiveLease(bid.entity, bid.pool_id)) return false;
    (void)EnsureStatsIndex(bid.entity, bid.pool_id);
    const f32 score = ComputeBidScore(bid);
    for (auto& existing : m_bids) {
        if (existing.active && existing.bid.entity == bid.entity && existing.bid.pool_id == bid.pool_id) {
            existing.bid = bid;
            existing.computed_score = score;
            return true;
        }
    }
    if (m_bid_count >= kMaxTicketBids) return false;
    for (auto& slot : m_bids) {
        if (!slot.active) {
            slot = PendingBid{.bid = bid, .computed_score = score, .submit_order = m_bid_count, .active = true};
            ++m_bid_count;
            return true;
        }
    }
    return false;
}

u16 TicketCoordinator::ResolveBids() noexcept {
    u16 awarded = 0u;
    for (u16 p = 0u; p < m_pool_count; ++p) ResolvePoolBids(p, awarded);
    ClearBids();
    return awarded;
}

void TicketCoordinator::ResolvePoolBids(u16 pool_index, u16& awarded_total) noexcept {
    PoolState& pool = m_pools[pool_index];
    if (pool.global_cooldown_remaining_sec > 0.0f) return;
    const u16 eff_cap = ScalePoolCapacity(pool.config, m_director);
    while (true) {
        u16 best_idx = kInvalidTicketSlot;
        for (u16 i = 0u; i < kMaxTicketBids; ++i) {
            const PendingBid& cand = m_bids[i];
            if (!cand.active || cand.bid.pool_id != pool.config.pool_id) continue;
            if (EntityCooldownRemaining(cand.bid.entity, cand.bid.pool_id) > 0.0f ||
                HasActiveLease(cand.bid.entity, cand.bid.pool_id)) {
                continue;
            }
            if (best_idx == kInvalidTicketSlot ||
                BidComesBefore(cand.bid, cand.computed_score, cand.submit_order, m_bids[best_idx].bid,
                               m_bids[best_idx].computed_score, m_bids[best_idx].submit_order)) {
                best_idx = i;
            }
        }
        if (best_idx == kInvalidTicketSlot) break;
        PendingBid& winner = m_bids[best_idx];
        u16 lease_slot = kInvalidTicketSlot;
        if (pool.active_count < eff_cap) {
            lease_slot = FindFreeLeaseSlot();
        } else if (pool.config.allow_preemption) {
            if (const auto victim = FindPreemptionVictim(pool.config.pool_id, winner.bid.priority_tier);
                victim.has_value()) {
                DeactivateLease(*victim, TicketEventKind::Preempted, false);
                lease_slot = *victim;
            }
        }
        if (lease_slot == kInvalidTicketSlot) break;
        (void)ActivateLease(lease_slot, pool, winner);
        winner.active = false;
        ++awarded_total;
    }
}

void TicketCoordinator::Tick(f32 dt_sec) noexcept {
    const f32 step = std::max(0.0f, dt_sec);
    m_sim_time_sec += step;
    m_director.phase_elapsed_sec += step;
    for (auto& st : m_stats) {
        if (!st.active) continue;
        if (st.cooldown_remaining_sec > 0.0f) {
            st.cooldown_remaining_sec = std::max(0.0f, st.cooldown_remaining_sec - step);
        }
        if (HasActiveLease(st.entity, st.pool_id)) {
            st.time_since_last_award_sec = 0.0f;
        } else {
            st.time_since_last_award_sec += step;
        }
    }
    for (u16 p = 0u; p < m_pool_count; ++p) {
        if (m_pools[p].global_cooldown_remaining_sec > 0.0f) {
            m_pools[p].global_cooldown_remaining_sec = std::max(0.0f, m_pools[p].global_cooldown_remaining_sec - step);
        }
    }
    for (u16 i = 0u; i < kMaxTicketLeases; ++i) {
        TicketLease& lease = m_leases[i];
        if (!lease.active) continue;
        lease.remaining_ttl_sec -= step;
        if (lease.remaining_ttl_sec <= 0.0f) {
            const f32 overshoot = std::min(step, -lease.remaining_ttl_sec);
            DeactivateLease(i, TicketEventKind::Expired, true, overshoot);
        }
    }
}

bool TicketCoordinator::Release(TicketHandle handle) noexcept {
    if (!IsLeaseActive(handle)) return false;
    DeactivateLease(handle.slot, TicketEventKind::Released, true);
    return true;
}

u16 TicketCoordinator::RevokeEntity(entt::entity entity) noexcept {
    if (entity == entt::null) return 0u;
    u16 revoked = 0u;
    for (u16 i = 0u; i < kMaxTicketLeases; ++i) {
        if (m_leases[i].active && m_leases[i].entity == entity) {
            DeactivateLease(i, TicketEventKind::Revoked, true);
            ++revoked;
        }
    }
    for (auto& pending : m_bids) {
        if (pending.active && pending.bid.entity == entity) {
            pending.active = false;
            if (m_bid_count > 0u) --m_bid_count;
        }
    }
    return revoked;
}

} // namespace sim
