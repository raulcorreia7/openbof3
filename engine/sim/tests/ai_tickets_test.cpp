#include <engine/sim/ai_tickets.hpp>

#include <array>
#include <atomic>
#include <cstdlib>
#include <doctest/doctest.h>
#include <entt/entity/registry.hpp>
#include <new>

#if defined(OPENBOF_AI_TICKETS_COUNT_ALLOCS) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
  #include <fixtures/allocation_counter.hpp>
#endif

namespace {

using namespace core;
using namespace core::literals;
using namespace sim;

constexpr TicketPoolId kCustomPoolId = "mod.custom_breath"_id;

TEST_CASE("ai_tickets: builtin pools, custom mod pool, and anti-dogpile AoE cap") {
    TicketArbiter coord;
    CHECK(coord.PoolCount() == kBuiltinTicketPoolCount);
    CHECK(ParseBuiltinPool("HeavyAoE") == BuiltinTicketPool::HeavyAoE);
    CHECK_FALSE(ParseBuiltinPool("Nope").has_value());
    CHECK(DirectorPhaseName(DirectorPhase::Peak) == "Peak");
    CHECK(TicketEventKindName(TicketEventKind::Preempted) == "Preempted");

    REQUIRE(coord.RegisterPool(TicketPoolConfig{
        .pool_id = kCustomPoolId,
        .base_capacity = 2u,
        .min_capacity = 1u,
        .max_capacity = 3u,
        .global_release_cooldown_sec = 0.0f,
        .default_per_entity_cooldown_sec = 0.0f,
        .default_lease_ttl_sec = 1.0f,
        .allow_preemption = true,
    }));
    CHECK(coord.FindPoolConfig(kCustomPoolId).has_value());

    entt::registry reg;
    const TicketPoolId aoe = BuiltinPoolId(BuiltinTicketPool::HeavyAoE);
    std::array<entt::entity, 8> enemies{};
    for (auto& e : enemies) e = reg.create();

    coord.SetDirectorState(DirectorPhase::BuildUp, 1.0f, 1.0f);
    CHECK(coord.EffectiveCapacity(aoe) == 1u);

    for (const auto e : enemies) {
        CHECK(coord.SubmitBid(TicketBid{.entity = e, .pool_id = aoe, .base_score = 10.0f}));
    }
    CHECK(coord.ResolveBids() == 1u);
    CHECK(coord.ActiveLeaseCount(aoe) == 1u);
    CHECK(coord.HasActiveLease(enemies[0], aoe));
}

TEST_CASE("ai_tickets: deterministic entity tie-breaking and starvation-fair rotation") {
    TicketArbiter coord;
    const TicketPoolId melee = "test.melee"_id;
    REQUIRE(coord.RegisterPool(TicketPoolConfig{
        .pool_id = melee,
        .base_capacity = 1u,
        .min_capacity = 1u,
        .max_capacity = 1u,
        .global_release_cooldown_sec = 0.0f,
        .default_per_entity_cooldown_sec = 0.0f,
        .default_lease_ttl_sec = 0.5f,
        .allow_preemption = false,
    }));

    entt::registry reg;
    const entt::entity e0 = reg.create();
    const entt::entity e1 = reg.create();
    const entt::entity e2 = reg.create();

    // Reverse submission order; lowest entt::entity ID wins ties deterministically.
    CHECK(coord.SubmitBid(TicketBid{.entity = e2, .pool_id = melee, .base_score = 5.0f}));
    CHECK(coord.SubmitBid(TicketBid{.entity = e1, .pool_id = melee, .base_score = 5.0f}));
    CHECK(coord.SubmitBid(TicketBid{.entity = e0, .pool_id = melee, .base_score = 5.0f}));
    CHECK(coord.ResolveBids() == 1u);
    CHECK(coord.HasActiveLease(e0, melee));

    // Tick past TTL so e0 expires while e1/e2 age.
    coord.Tick(0.6f);
    CHECK_FALSE(coord.HasActiveLease(e0, melee));
    CHECK(coord.TimeSinceLastAward(e1, melee) == doctest::Approx(0.6f));
    CHECK(coord.TimeSinceLastAward(e2, melee) == doctest::Approx(0.6f));

    CHECK(coord.SubmitBid(TicketBid{.entity = e0, .pool_id = melee, .base_score = 5.0f}));
    CHECK(coord.SubmitBid(TicketBid{.entity = e1, .pool_id = melee, .base_score = 5.0f}));
    CHECK(coord.SubmitBid(TicketBid{.entity = e2, .pool_id = melee, .base_score = 5.0f}));
    CHECK(coord.ResolveBids() == 1u);
    CHECK(coord.HasActiveLease(e1, melee));

    coord.Tick(0.6f);
    CHECK(coord.SubmitBid(TicketBid{.entity = e0, .pool_id = melee, .base_score = 5.0f}));
    CHECK(coord.SubmitBid(TicketBid{.entity = e1, .pool_id = melee, .base_score = 5.0f}));
    CHECK(coord.SubmitBid(TicketBid{.entity = e2, .pool_id = melee, .base_score = 5.0f}));
    CHECK(coord.ResolveBids() == 1u);
    CHECK(coord.HasActiveLease(e2, melee));
}

TEST_CASE("ai_tickets: TTL expiry, stun/KO RevokeEntity, global and per-entity cooldowns") {
    TicketArbiter coord;
    const TicketPoolId pool = "test.cd"_id;
    REQUIRE(coord.RegisterPool(TicketPoolConfig{
        .pool_id = pool,
        .base_capacity = 2u,
        .min_capacity = 2u,
        .max_capacity = 2u,
        .global_release_cooldown_sec = 0.5f,
        .default_per_entity_cooldown_sec = 2.0f,
        .default_lease_ttl_sec = 1.0f,
        .allow_preemption = false,
    }));

    entt::registry reg;
    const entt::entity a = reg.create();
    const entt::entity b = reg.create();

    CHECK(coord.SubmitBid(TicketBid{.entity = a, .pool_id = pool, .base_score = 1.0f}));
    CHECK(coord.ResolveBids() == 1u);
    const auto h_a = coord.FindActiveLease(a, pool);
    REQUIRE(h_a.has_value());

    // Revoking a stunned/KO'd entity frees the lease and starts cooldowns.
    CHECK(coord.RevokeEntity(a) == 1u);
    CHECK_FALSE(coord.IsLeaseActive(*h_a));
    CHECK(coord.GlobalCooldownRemaining(pool) == doctest::Approx(0.5f));
    CHECK(coord.EntityCooldownRemaining(a, pool) == doctest::Approx(2.0f));

    // Global cooldown blocks b right away.
    CHECK(coord.SubmitBid(TicketBid{.entity = b, .pool_id = pool, .base_score = 10.0f}));
    CHECK(coord.ResolveBids() == 0u);

    // After global cooldown clears, b wins while a is still on per-entity cooldown.
    coord.Tick(0.6f);
    CHECK(coord.SubmitBid(TicketBid{.entity = a, .pool_id = pool, .base_score = 100.0f}));
    CHECK(coord.SubmitBid(TicketBid{.entity = b, .pool_id = pool, .base_score = 1.0f}));
    CHECK(coord.ResolveBids() == 1u);
    CHECK(coord.HasActiveLease(b, pool));
    CHECK_FALSE(coord.HasActiveLease(a, pool));

    // After per-entity cooldown expires, a can win again.
    coord.Tick(1.5f);
    CHECK(coord.EntityCooldownRemaining(a, pool) == doctest::Approx(0.0f));
    CHECK(coord.SubmitBid(TicketBid{.entity = a, .pool_id = pool, .base_score = 1.0f}));
    CHECK(coord.ResolveBids() == 1u);
    CHECK(coord.HasActiveLease(a, pool));
}

TEST_CASE("ai_tickets: priority preemption respects preemptible and allow_preemption") {
    TicketArbiter coord;
    const TicketPoolId pool = "test.preempt"_id;
    REQUIRE(coord.RegisterPool(TicketPoolConfig{
        .pool_id = pool,
        .base_capacity = 1u,
        .min_capacity = 1u,
        .max_capacity = 1u,
        .allow_preemption = true,
    }));

    entt::registry reg;
    const entt::entity grunt = reg.create();
    const entt::entity captain = reg.create();
    const entt::entity boss = reg.create();

    CHECK(coord.SubmitBid(
        TicketBid{.entity = grunt, .pool_id = pool, .base_score = 50.0f, .priority_tier = 1u, .preemptible = true}));
    CHECK(coord.ResolveBids() == 1u);
    const auto grunt_h = coord.FindActiveLease(grunt, pool);
    REQUIRE(grunt_h.has_value());

    // Captain (tier 2) preempts grunt (tier 1) and marks self non-preemptible.
    CHECK(coord.SubmitBid(
        TicketBid{.entity = captain, .pool_id = pool, .base_score = 1.0f, .priority_tier = 2u, .preemptible = false}));
    CHECK(coord.ResolveBids() == 1u);
    CHECK_FALSE(coord.IsLeaseActive(*grunt_h));
    CHECK(coord.HasActiveLease(captain, pool));

    // Boss (tier 5) cannot preempt non-preemptible captain.
    CHECK(coord.SubmitBid(
        TicketBid{.entity = boss, .pool_id = pool, .base_score = 99.0f, .priority_tier = 5u, .preemptible = false}));
    CHECK(coord.ResolveBids() == 0u);
    CHECK(coord.HasActiveLease(captain, pool));
}

TEST_CASE("ai_tickets: AI Director pacing scales effective pool capacities") {
    TicketArbiter coord;
    const TicketPoolId melee = BuiltinPoolId(BuiltinTicketPool::MeleeAttack);

    coord.SetDirectorState(DirectorPhase::Relax, 0.0f, 1.0f);
    CHECK(coord.EffectiveCapacity(melee) == 1u);

    coord.SetDirectorState(DirectorPhase::BuildUp, 1.0f, 1.0f);
    CHECK(coord.EffectiveCapacity(melee) == 2u);

    coord.SetDirectorState(DirectorPhase::Peak, 1.5f, 1.2f);
    CHECK(coord.EffectiveCapacity(melee) == 4u);

    coord.SetDirectorState(DirectorPhase::BuildUp, 2.0f, 1.0f);
    CHECK(coord.EffectiveCapacity(melee) == 4u);
}

TEST_CASE("ai_tickets: BehaviorTree and Blackboard bridge plus editor snapshot") {
    TicketArbiter coord;
    BtCallbackTable cb;
    RegisterTicketBtCallbacks(cb);

    BtNodeDesc root{};
    root.type = BtNodeType::Sequence;
    root.name = "ticket_seq";
    root.children.push_back(
        BtNodeDesc{.type = BtNodeType::Action, .name = "acquire", .callback = "ticket_acquire_or_wait"});
    root.children.push_back(BtNodeDesc{.type = BtNodeType::Condition, .name = "has", .callback = "ticket_has_lease"});
    root.children.push_back(BtNodeDesc{.type = BtNodeType::Action, .name = "release", .callback = "ticket_release"});

    const auto tree = BehaviorTree::Build(root, cb);
    REQUIRE(tree.has_value());
    BtInstance inst;
    inst.Bind(*tree);

    entt::registry reg;
    const entt::entity e = reg.create();
    const TicketPoolId pool = BuiltinPoolId(BuiltinTicketPool::RangedAttack);
    Blackboard bb(12u);
    bb.SetId(kBbTicketPoolKey, pool);
    bb.SetF64(kBbTicketBaseScoreKey, 10.0);
    bb.SetF64(kBbTicketTtlKey, 2.0);
    bb.SetI64(kBbTicketPriorityTierKey, 1);
    bb.SetBool(kBbTicketPreemptibleKey, true);

    BtTicketBridge bridge{.arbiter = &coord, .default_pool = pool};
    BtContext ctx{.entity = e, .blackboard = &bb, .dt = 0.016f, .user_data = &bridge};

    // First tick submits a bid and waits.
    CHECK(tree->Tick(inst, ctx) == BtStatus::Running);
    CHECK(coord.PendingBidCount() == 1u);

    // Resolving awards the ticket; next tick sees lease, succeeds, and releases it.
    CHECK(coord.ResolveBids() == 1u);
    CHECK(tree->Tick(inst, ctx) == BtStatus::Success);
    CHECK_FALSE(coord.HasActiveLease(e, pool));

    TicketSnapshot snap{};
    coord.CaptureSnapshot(snap);
    CHECK(snap.pool_count == kBuiltinTicketPoolCount);
    CHECK(snap.trace_count == 2u);
    CHECK(snap.recent_events[0].kind == TicketEventKind::Awarded);
    CHECK(snap.recent_events[1].kind == TicketEventKind::Released);
}

TEST_CASE("ai_tickets: zero heap allocations during steady-state bid/resolve/tick") {
    TicketArbiter coord;
    const TicketPoolId melee = BuiltinPoolId(BuiltinTicketPool::MeleeAttack);
    entt::registry reg;
    std::array<entt::entity, 4> actors{};
    for (auto& a : actors) a = reg.create();
    TicketSnapshot snap{};

#if defined(OPENBOF_AI_TICKETS_COUNT_ALLOCS) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    const fixtures::AllocationCounter alloc_counter;
#endif
    for (u32 step = 0u; step < 200u; ++step) {
        for (const auto a : actors) {
            (void)coord.SubmitBid(TicketBid{.entity = a, .pool_id = melee, .base_score = 1.0f});
        }
        (void)coord.ResolveBids();
        coord.Tick(0.25f);
        coord.CaptureSnapshot(snap);
    }
#if defined(OPENBOF_AI_TICKETS_COUNT_ALLOCS) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    CHECK(alloc_counter.Finish() == 0u);
#endif
    CHECK(snap.sim_time_sec == doctest::Approx(50.0f));
}

TEST_CASE("ai_tickets: 64-bidder resolution preserves deterministic order, cooldowns, and revocation") {
    TicketArbiter coord;
    const TicketPoolId melee = BuiltinPoolId(BuiltinTicketPool::MeleeAttack);
    const TicketPoolId ranged = BuiltinPoolId(BuiltinTicketPool::RangedAttack);
    coord.SetDirectorState(DirectorPhase::Peak, 2.0f, 2.0f);

    entt::registry reg;
    constexpr usize kCount = 64u;
    std::array<entt::entity, kCount> actors{};
    for (auto& a : actors) a = reg.create();

    // Submit in reverse order so lowest entity ID wins ties within each priority tier.
    for (usize i = kCount; i > 0u; --i) {
        const usize idx = i - 1u;
        const TicketPoolId pool = (idx % 2u == 0u) ? melee : ranged;
        REQUIRE(coord.SubmitBid(TicketBid{
            .entity = actors[idx],
            .pool_id = pool,
            .base_score = 10.0f,
            .requested_ttl_sec = 0.5f,
            .per_entity_cooldown_sec = 0.25f,
            .priority_tier = static_cast<u8>(idx % 4u),
        }));
    }

    const u16 melee_cap = coord.EffectiveCapacity(melee);
    const u16 ranged_cap = coord.EffectiveCapacity(ranged);
    CHECK(coord.ResolveBids() == melee_cap + ranged_cap);
    CHECK(coord.ActiveLeaseCount(melee) == melee_cap);
    CHECK(coord.ActiveLeaseCount(ranged) == ranged_cap);

    // Highest tier in melee (even indices) is tier 2 (idx % 4 == 2), starting at lowest entity ID (2, 6, 10, ...).
    CHECK(coord.HasActiveLease(actors[2], melee));
    CHECK(coord.HasActiveLease(actors[6], melee));
    // Highest tier in ranged (odd indices) is tier 3 (idx % 4 == 3), starting at lowest entity ID (3, 7, 11, ...).
    CHECK(coord.HasActiveLease(actors[3], ranged));
    CHECK(coord.HasActiveLease(actors[7], ranged));

    CHECK(coord.RevokeEntity(actors[2]) == 1u);
    CHECK_FALSE(coord.HasActiveLease(actors[2], melee));
    CHECK(coord.EntityCooldownRemaining(actors[2], melee) == doctest::Approx(0.25f));

    coord.Tick(0.6f);
    CHECK(coord.TotalActiveLeaseCount() == 0u);
    CHECK(coord.TimeSinceLastAward(actors[0], melee) == doctest::Approx(0.6f));
}

} // namespace
