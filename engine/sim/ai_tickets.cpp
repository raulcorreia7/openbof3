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

TicketArbiter::TicketArbiter() noexcept {
    Reset();
}

void TicketArbiter::Reset() noexcept {
    m_pools.fill(PoolState{});
    m_bids.fill(PendingBid{});
    m_leases.fill(TicketLease{});
    m_stats.fill(EntityPoolStats{});
    m_stats_hash.fill(kInvalidTicketSlot);
    m_trace.fill(TicketTraceEvent{});
    m_director = DirectorIntensity{};
    m_sim_time_sec = 0.0f;
    m_next_generation = 1u;
    m_pool_count = 0u;
    m_bid_count = 0u;
    m_bid_high_water = 0u;
    m_stats_high_water = 0u;
    m_lease_high_water = 0u;
    m_trace_head = 0u;
    m_trace_count = 0u;
    for (usize i = 0u; i < kBuiltinTicketPoolCount; ++i) {
        (void)RegisterPool(static_cast<BuiltinTicketPool>(i));
    }
}

void TicketArbiter::ClearBids() noexcept {
    for (u16 i = 0u; i < m_bid_high_water; ++i) {
        m_bids[i] = PendingBid{};
    }
    m_bid_count = 0u;
    m_bid_high_water = 0u;
}

void TicketArbiter::ClearTrace() noexcept {
    m_trace_head = 0u;
    m_trace_count = 0u;
}

bool TicketArbiter::RegisterPool(const TicketPoolConfig& config) noexcept {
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

bool TicketArbiter::RegisterPool(BuiltinTicketPool pool) noexcept {
    return RegisterPool(DefaultPoolConfig(pool));
}

Opt<TicketPoolConfig> TicketArbiter::FindPoolConfig(TicketPoolId pool_id) const noexcept {
    const auto idx = FindPoolIndex(pool_id);
    return idx.has_value() ? Opt<TicketPoolConfig>{m_pools[*idx].config} : std::nullopt;
}

void TicketArbiter::SetDirector(const DirectorIntensity& director) noexcept {
    m_director.phase = director.phase;
    m_director.intensity = std::clamp(director.intensity, kMinDirectorIntensity, kMaxDirectorIntensity);
    m_director.pressure = std::clamp(director.pressure, kMinDirectorIntensity, kMaxDirectorIntensity);
    m_director.phase_elapsed_sec = std::max(0.0f, director.phase_elapsed_sec);
}

void TicketArbiter::SetDirectorState(DirectorPhase phase, f32 intensity, f32 pressure) noexcept {
    const bool phase_changed = phase != m_director.phase;
    m_director.phase = phase;
    m_director.intensity = std::clamp(intensity, kMinDirectorIntensity, kMaxDirectorIntensity);
    m_director.pressure = std::clamp(pressure, kMinDirectorIntensity, kMaxDirectorIntensity);
    if (phase_changed) m_director.phase_elapsed_sec = 0.0f;
}

u16 TicketArbiter::EffectiveCapacity(TicketPoolId pool_id) const noexcept {
    const auto idx = FindPoolIndex(pool_id);
    return idx.has_value() ? ScalePoolCapacity(m_pools[*idx].config, m_director) : 0u;
}

bool TicketArbiter::SubmitBid(const TicketBid& bid) noexcept {
    if (bid.entity == entt::null || !FindPoolIndex(bid.pool_id).has_value()) return false;
    const auto existing_stats = FindStatsIndex(bid.entity, bid.pool_id);
    if (existing_stats.has_value() && m_stats[*existing_stats].active_lease_slot != kInvalidTicketSlot) return false;
    const u16 s_idx = existing_stats.has_value() ? *existing_stats : EnsureStatsIndex(bid.entity, bid.pool_id);
    const f32 score = bid.base_score + (bid.starvation_weight * m_stats[s_idx].time_since_last_award_sec);
    u16 first_free = kInvalidTicketSlot;
    for (u16 i = 0u; i < m_bid_high_water; ++i) {
        PendingBid& slot = m_bids[i];
        if (!slot.active) {
            if (first_free == kInvalidTicketSlot) first_free = i;
            continue;
        }
        if (slot.bid.entity == bid.entity && slot.bid.pool_id == bid.pool_id) {
            slot.bid = bid;
            slot.computed_score = score;
            return true;
        }
    }
    if (m_bid_count >= kMaxTicketBids) return false;
    if (first_free == kInvalidTicketSlot) {
        first_free = m_bid_high_water++;
    }
    m_bids[first_free] = PendingBid{.bid = bid, .computed_score = score, .submit_order = m_bid_count, .active = true};
    ++m_bid_count;
    return true;
}

u16 TicketArbiter::ResolveBids() noexcept {
    if (m_bid_count == 0u) return 0u;
    std::array<u16, kMaxTicketPools> counts{};
    std::array<u16, kMaxTicketBids> pool_of_bid{};
    std::array<u16, kMaxTicketBids> stats_of_bid{};
    pool_of_bid.fill(kInvalidTicketSlot);

    for (u16 i = 0u; i < m_bid_high_water; ++i) {
        const PendingBid& cand = m_bids[i];
        if (!cand.active) continue;
        const auto p_idx = FindPoolIndex(cand.bid.pool_id);
        if (!p_idx.has_value() || m_pools[*p_idx].global_cooldown_remaining_sec > 0.0f) continue;
        const auto s_idx = FindStatsIndex(cand.bid.entity, cand.bid.pool_id);
        if (s_idx.has_value() && (m_stats[*s_idx].cooldown_remaining_sec > 0.0f ||
                                  m_stats[*s_idx].active_lease_slot != kInvalidTicketSlot)) {
            continue;
        }
        pool_of_bid[i] = *p_idx;
        stats_of_bid[i] = s_idx.value_or(kInvalidTicketSlot);
        ++counts[*p_idx];
    }

    std::array<u16, kMaxTicketPools> offsets{};
    u16 total = 0u;
    for (u16 p = 0u; p < m_pool_count; ++p) {
        offsets[p] = total;
        total = static_cast<u16>(total + counts[p]);
    }
    std::array<u16, kMaxTicketPools> write_pos = offsets;
    std::array<u16, kMaxTicketBids> bucketed{};
    for (u16 i = 0u; i < m_bid_high_water; ++i) {
        const u16 p = pool_of_bid[i];
        if (p != kInvalidTicketSlot) bucketed[write_pos[p]++] = i;
    }

    u16 awarded = 0u;
    u16 free_lease_cursor = 0u;
    for (u16 p = 0u; p < m_pool_count; ++p) {
        if (counts[p] == 0u) continue;
        ResolvePoolBids(p, std::span<u16>{bucketed.data() + offsets[p], counts[p]}, stats_of_bid, free_lease_cursor,
                        awarded);
    }
    ClearBids();
    return awarded;
}

void TicketArbiter::ResolvePoolBids(u16 pool_index, std::span<u16> candidates, Span<const u16> stats_of_bid,
                                    u16& free_lease_cursor, u16& awarded_total) noexcept {
    PoolState& pool = m_pools[pool_index];
    const u16 eff_cap = ScalePoolCapacity(pool.config, m_director);
    std::ranges::sort(candidates, [this](u16 a, u16 b) noexcept {
        return BidComesBefore(m_bids[a].bid, m_bids[a].computed_score, m_bids[a].submit_order, m_bids[b].bid,
                              m_bids[b].computed_score, m_bids[b].submit_order);
    });
    for (const u16 bid_idx : candidates) {
        PendingBid& winner = m_bids[bid_idx];
        u16 lease_slot = kInvalidTicketSlot;
        if (pool.active_count < eff_cap) {
            lease_slot = FindFreeLeaseSlot(free_lease_cursor);
            if (lease_slot != kInvalidTicketSlot) free_lease_cursor = static_cast<u16>(lease_slot + 1u);
        } else if (pool.config.allow_preemption) {
            if (const auto victim = FindPreemptionVictim(pool.config.pool_id, winner.bid.priority_tier);
                victim.has_value()) {
                DeactivateLease(*victim, TicketEventKind::Preempted, false);
                lease_slot = *victim;
            }
        }
        if (lease_slot == kInvalidTicketSlot) break;
        const u16 s_idx = stats_of_bid[bid_idx] != kInvalidTicketSlot
                              ? stats_of_bid[bid_idx]
                              : EnsureStatsIndex(winner.bid.entity, pool.config.pool_id);
        (void)ActivateLease(lease_slot, pool_index, s_idx, winner);
        winner.active = false;
        ++awarded_total;
    }
}

void TicketArbiter::Tick(f32 dt_sec) noexcept {
    const f32 step = std::max(0.0f, dt_sec);
    m_sim_time_sec += step;
    m_director.phase_elapsed_sec += step;
    for (u16 i = 0u; i < m_stats_high_water; ++i) {
        EntityPoolStats& st = m_stats[i];
        if (!st.active) continue;
        if (st.cooldown_remaining_sec > 0.0f) {
            st.cooldown_remaining_sec = std::max(0.0f, st.cooldown_remaining_sec - step);
        }
        if (st.active_lease_slot != kInvalidTicketSlot) {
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
    for (u16 i = 0u; i < m_lease_high_water; ++i) {
        TicketLease& lease = m_leases[i];
        if (!lease.active) continue;
        lease.remaining_ttl_sec -= step;
        if (lease.remaining_ttl_sec <= 0.0f) {
            const f32 overshoot = std::min(step, -lease.remaining_ttl_sec);
            DeactivateLease(i, TicketEventKind::Expired, true, overshoot);
        }
    }
}

bool TicketArbiter::Release(TicketHandle handle) noexcept {
    if (!IsLeaseActive(handle)) return false;
    DeactivateLease(handle.slot, TicketEventKind::Released, true);
    return true;
}

u16 TicketArbiter::RevokeEntity(entt::entity entity) noexcept {
    if (entity == entt::null) return 0u;
    u16 revoked = 0u;
    for (u16 i = 0u; i < m_lease_high_water; ++i) {
        if (m_leases[i].active && m_leases[i].entity == entity) {
            DeactivateLease(i, TicketEventKind::Revoked, true);
            ++revoked;
        }
    }
    for (u16 i = 0u; i < m_bid_high_water; ++i) {
        PendingBid& pending = m_bids[i];
        if (pending.active && pending.bid.entity == entity) {
            pending.active = false;
            if (m_bid_count > 0u) --m_bid_count;
        }
    }
    return revoked;
}

} // namespace sim
