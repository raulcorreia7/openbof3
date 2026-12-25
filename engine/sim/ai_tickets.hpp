#pragma once

// Deterministic zero-allocation Combat & Action Ticket Coordinator.
// Supports typed extensible ticket pools, AI Director intensity pacing,
// starvation-fair weighted bidding, preemption, lease TTL auto-reclaim,
// entity revocation, BehaviorTree/Blackboard integration, and snapshots.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/behavior_tree.hpp>

#include <array>
#include <entt/entity/entity.hpp>

namespace sim {

using TicketPoolId = core::StrID;

inline constexpr u16 kInvalidTicketSlot = 0xFFFFu;
inline constexpr usize kBuiltinTicketPoolCount = 7u;
inline constexpr usize kMaxTicketPools = 32u;
inline constexpr usize kMaxTicketBids = 64u;
inline constexpr usize kMaxTicketLeases = 64u;
inline constexpr usize kMaxTicketStatsEntries = 128u;
inline constexpr usize kTicketStatsHashSize = 256u;
inline constexpr usize kMaxTicketTraceEvents = 64u;

inline constexpr u16 kDefaultPoolCapacity = 2u;
inline constexpr u16 kDefaultMinPoolCapacity = 1u;
inline constexpr u16 kDefaultMaxPoolCapacity = 4u;
inline constexpr f32 kDefaultLeaseTtlSec = 2.0f;
inline constexpr f32 kDefaultStarvationWeight = 1.0f;

inline constexpr f32 kMinDirectorIntensity = 0.0f;
inline constexpr f32 kDefaultDirectorIntensity = 1.0f;
inline constexpr f32 kMaxDirectorIntensity = 2.0f;
inline constexpr f32 kDefaultDirectorPressure = 1.0f;

inline constexpr core::StrID kBbTicketPoolKey{"ticket.pool"};
inline constexpr core::StrID kBbTicketSlotKey{"ticket.slot"};
inline constexpr core::StrID kBbTicketGenKey{"ticket.gen"};
inline constexpr core::StrID kBbTicketBaseScoreKey{"ticket.base_score"};
inline constexpr core::StrID kBbTicketStarvationWeightKey{"ticket.starvation_weight"};
inline constexpr core::StrID kBbTicketPriorityTierKey{"ticket.priority_tier"};
inline constexpr core::StrID kBbTicketTtlKey{"ticket.ttl_sec"};
inline constexpr core::StrID kBbTicketPreemptibleKey{"ticket.preemptible"};

inline constexpr core::StrID kBtCondHasTicketId{"ticket_has_lease"};
inline constexpr core::StrID kBtActBidTicketId{"ticket_bid"};
inline constexpr core::StrID kBtActAcquireOrWaitTicketId{"ticket_acquire_or_wait"};
inline constexpr core::StrID kBtActReleaseTicketId{"ticket_release"};

enum class BuiltinTicketPool : u8 {
    MeleeAttack = 0u,
    RangedAttack = 1u,
    HeavyAoE = 2u,
    HealSupport = 3u,
    DebuffControl = 4u,
    FlankMove = 5u,
    BossSignature = 6u,
};

enum class DirectorPhase : u8 {
    BuildUp = 0u,
    Peak = 1u,
    Relax = 2u,
};

enum class TicketEventKind : u8 {
    Awarded = 0u,
    Released = 1u,
    Expired = 2u,
    Revoked = 3u,
    Preempted = 4u,
};

struct TicketPoolConfig {
    TicketPoolId pool_id{};
    u16 base_capacity = kDefaultPoolCapacity;
    u16 min_capacity = kDefaultMinPoolCapacity;
    u16 max_capacity = kDefaultMaxPoolCapacity;
    f32 global_release_cooldown_sec = 0.0f;
    f32 default_per_entity_cooldown_sec = 0.0f;
    f32 default_lease_ttl_sec = kDefaultLeaseTtlSec;
    bool allow_preemption = false;

    constexpr bool operator==(const TicketPoolConfig&) const noexcept = default;
};

struct DirectorIntensity {
    DirectorPhase phase = DirectorPhase::BuildUp;
    f32 intensity = kDefaultDirectorIntensity;
    f32 pressure = kDefaultDirectorPressure;
    f32 phase_elapsed_sec = 0.0f;

    constexpr bool operator==(const DirectorIntensity&) const noexcept = default;
};

struct TicketHandle {
    u32 generation = 0u;
    u16 slot = kInvalidTicketSlot;

    [[nodiscard]] constexpr bool Valid() const noexcept { return slot != kInvalidTicketSlot && generation != 0u; }
    constexpr bool operator==(const TicketHandle&) const noexcept = default;
};

struct TicketBid {
    entt::entity entity = entt::null;
    TicketPoolId pool_id{};
    f32 base_score = 0.0f;
    f32 starvation_weight = kDefaultStarvationWeight;
    f32 requested_ttl_sec = 0.0f;
    f32 per_entity_cooldown_sec = -1.0f;
    u8 priority_tier = 0u;
    bool preemptible = true;
};

struct TicketLease {
    TicketHandle handle{};
    entt::entity entity = entt::null;
    TicketPoolId pool_id{};
    f32 remaining_ttl_sec = 0.0f;
    f32 total_ttl_sec = 0.0f;
    f32 awarded_score = 0.0f;
    f32 per_entity_cooldown_sec = 0.0f;
    u16 stats_slot = kInvalidTicketSlot;
    u8 priority_tier = 0u;
    bool preemptible = true;
    bool active = false;
};

struct TicketTraceEvent {
    TicketEventKind kind = TicketEventKind::Awarded;
    TicketPoolId pool_id{};
    entt::entity entity = entt::null;
    u32 generation = 0u;
    f32 score = 0.0f;
    u8 priority_tier = 0u;
};

struct TicketPoolSnapshot {
    TicketPoolId pool_id{};
    u16 effective_capacity = 0u;
    u16 active_count = 0u;
    u16 pending_bid_count = 0u;
    f32 global_cooldown_remaining_sec = 0.0f;
};

struct TicketSnapshot {
    DirectorIntensity director{};
    f32 sim_time_sec = 0.0f;
    u16 pool_count = 0u;
    u16 active_lease_count = 0u;
    u16 trace_count = 0u;
    std::array<TicketPoolSnapshot, kMaxTicketPools> pools{};
    std::array<TicketLease, kMaxTicketLeases> active_leases{};
    std::array<TicketTraceEvent, kMaxTicketTraceEvents> recent_events{};
};

[[nodiscard]] StrView BuiltinPoolName(BuiltinTicketPool pool) noexcept;
[[nodiscard]] TicketPoolId BuiltinPoolId(BuiltinTicketPool pool) noexcept;
[[nodiscard]] Opt<BuiltinTicketPool> ParseBuiltinPool(StrView name) noexcept;
[[nodiscard]] TicketPoolConfig DefaultPoolConfig(BuiltinTicketPool pool) noexcept;
[[nodiscard]] StrView DirectorPhaseName(DirectorPhase phase) noexcept;
[[nodiscard]] StrView TicketEventKindName(TicketEventKind kind) noexcept;
[[nodiscard]] u16 ScalePoolCapacity(const TicketPoolConfig& cfg, const DirectorIntensity& director) noexcept;

// Fixed-capacity, zero-allocation arbiter for combat and action tickets.
class TicketArbiter {
public:
    TicketArbiter() noexcept;

    void Reset() noexcept;
    void ClearBids() noexcept;
    void ClearTrace() noexcept;

    bool RegisterPool(const TicketPoolConfig& config) noexcept;
    bool RegisterPool(BuiltinTicketPool pool) noexcept;
    [[nodiscard]] Opt<TicketPoolConfig> FindPoolConfig(TicketPoolId pool_id) const noexcept;
    [[nodiscard]] u16 PoolCount() const noexcept { return m_pool_count; }

    void SetDirector(const DirectorIntensity& director) noexcept;
    void SetDirectorState(DirectorPhase phase, f32 intensity, f32 pressure = kDefaultDirectorPressure) noexcept;
    [[nodiscard]] const DirectorIntensity& Director() const noexcept { return m_director; }
    [[nodiscard]] u16 EffectiveCapacity(TicketPoolId pool_id) const noexcept;

    bool SubmitBid(const TicketBid& bid) noexcept;
    u16 ResolveBids() noexcept;
    void Tick(f32 dt_sec) noexcept;

    bool Release(TicketHandle handle) noexcept;
    u16 RevokeEntity(entt::entity entity) noexcept;

    [[nodiscard]] bool IsLeaseActive(TicketHandle handle) const noexcept;
    [[nodiscard]] Opt<TicketHandle> FindActiveLease(entt::entity entity, TicketPoolId pool_id) const noexcept;
    [[nodiscard]] Opt<TicketLease> GetLease(TicketHandle handle) const noexcept;
    [[nodiscard]] bool HasActiveLease(entt::entity entity, TicketPoolId pool_id) const noexcept;
    [[nodiscard]] u16 ActiveLeaseCount(TicketPoolId pool_id) const noexcept;
    [[nodiscard]] u16 TotalActiveLeaseCount() const noexcept;
    [[nodiscard]] u16 PendingBidCount() const noexcept { return m_bid_count; }
    [[nodiscard]] f32 GlobalCooldownRemaining(TicketPoolId pool_id) const noexcept;
    [[nodiscard]] f32 EntityCooldownRemaining(entt::entity entity, TicketPoolId pool_id) const noexcept;
    [[nodiscard]] f32 TimeSinceLastAward(entt::entity entity, TicketPoolId pool_id) const noexcept;
    [[nodiscard]] f32 SimTimeSec() const noexcept { return m_sim_time_sec; }

    void CaptureSnapshot(TicketSnapshot& out_snapshot) const noexcept;

private:
    struct PoolState {
        TicketPoolConfig config{};
        f32 global_cooldown_remaining_sec = 0.0f;
        u16 active_count = 0u;
        bool registered = false;
    };

    struct PendingBid {
        TicketBid bid{};
        f32 computed_score = 0.0f;
        u16 submit_order = 0u;
        bool active = false;
    };

    struct EntityPoolStats {
        entt::entity entity = entt::null;
        TicketPoolId pool_id{};
        f32 time_since_last_award_sec = 0.0f;
        f32 cooldown_remaining_sec = 0.0f;
        u16 active_lease_slot = kInvalidTicketSlot;
        bool active = false;
    };

    [[nodiscard]] Opt<u16> FindPoolIndex(TicketPoolId pool_id) const noexcept;
    [[nodiscard]] Opt<u16> FindStatsIndex(entt::entity entity, TicketPoolId pool_id) const noexcept;
    [[nodiscard]] u16 EnsureStatsIndex(entt::entity entity, TicketPoolId pool_id) noexcept;
    void InsertStatsHash(u16 stats_index) noexcept;
    void RebuildStatsHash() noexcept;
    [[nodiscard]] u16 FindFreeLeaseSlot(u16 start_slot = 0u) const noexcept;
    [[nodiscard]] Opt<u16> FindPreemptionVictim(TicketPoolId pool_id, u8 challenger_tier) const noexcept;
    void DeactivateLease(u16 slot, TicketEventKind kind, bool start_cooldowns,
                         f32 elapsed_after_expiry = 0.0f) noexcept;
    [[nodiscard]] TicketHandle ActivateLease(u16 slot, u16 pool_index, u16 stats_index,
                                             const PendingBid& pending) noexcept;
    void RecordEvent(TicketEventKind kind, const TicketLease& lease) noexcept;
    void ResolvePoolBids(u16 pool_index, std::span<u16> candidates, Span<const u16> stats_of_bid,
                         u16& free_lease_cursor, u16& awarded_total) noexcept;

    std::array<PoolState, kMaxTicketPools> m_pools{};
    std::array<PendingBid, kMaxTicketBids> m_bids{};
    std::array<TicketLease, kMaxTicketLeases> m_leases{};
    std::array<EntityPoolStats, kMaxTicketStatsEntries> m_stats{};
    std::array<u16, kTicketStatsHashSize> m_stats_hash{};
    std::array<TicketTraceEvent, kMaxTicketTraceEvents> m_trace{};
    DirectorIntensity m_director{};
    f32 m_sim_time_sec = 0.0f;
    u32 m_next_generation = 1u;
    u16 m_pool_count = 0u;
    u16 m_bid_count = 0u;
    u16 m_bid_high_water = 0u;
    u16 m_stats_high_water = 0u;
    u16 m_lease_high_water = 0u;
    u16 m_trace_head = 0u;
    u16 m_trace_count = 0u;
};

struct BtTicketBridge {
    TicketArbiter* arbiter = nullptr;
    TicketPoolId default_pool{};
    void* user_data = nullptr;
};

void WriteTicketHandle(Blackboard& bb, TicketHandle handle);
[[nodiscard]] TicketHandle ReadTicketHandle(const Blackboard& bb) noexcept;
void ClearTicketHandle(Blackboard& bb) noexcept;

[[nodiscard]] bool BtConditionHasTicket(const BtContext& ctx);
[[nodiscard]] BtStatus BtActionBidTicket(BtContext& ctx);
[[nodiscard]] BtStatus BtActionAcquireOrWaitTicket(BtContext& ctx);
[[nodiscard]] BtStatus BtActionReleaseTicket(BtContext& ctx);
void RegisterTicketBtCallbacks(BtCallbackTable& callbacks);

} // namespace sim
