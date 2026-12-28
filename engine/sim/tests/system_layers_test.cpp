#include <engine/sim/scheduler.hpp>

#include <doctest/doctest.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace system_layers_test {

using core::i32;

struct LayerProbe {
    i32 base_hits = 0;
    i32 base_seq = 0;
    i32 replacement_hits = 0;
    i32 replacement_seq = 0;
};

} // namespace system_layers_test

namespace {

using namespace sim;
using namespace core::literals;
using namespace core;
using namespace system_layers_test;

TEST_CASE("system_layers: duplicate registration rejected across phases") {
    PhaseScheduler scheduler;
    std::vector<std::string> order;

    const auto emit = [&order](std::string label) {
        return [&order, label = std::move(label)](f64) { order.push_back(label); };
    };

    CHECK(scheduler.TryRegisterSystem(SimPhase::Sim, "core"_id, emit("core")));
    CHECK_FALSE(scheduler.TryRegisterSystem(SimPhase::Sim, "core"_id, emit("core_duplicate")));
    CHECK_FALSE(scheduler.TryRegisterSystem(SimPhase::PostSim, "core"_id, emit("core_cross_phase")));
    CHECK_FALSE(scheduler.TryRegisterSystem(SimPhase::Count, "bad_phase"_id, emit("bad_phase")));
    CHECK_FALSE(scheduler.TryRegisterSystem(SimPhase::Sim, "no_fn"_id, SystemFn{}));
    CHECK_FALSE(scheduler.TryRegisterSystem(SimPhase::Sim, StrID{}, emit("empty_id")));

    // Legacy registration updates a system in its own phase but rejects another phase.
    scheduler.RegisterSystem(SimPhase::Sim, "legacy"_id, emit("legacy_v1"), 5);
    scheduler.RegisterSystem(SimPhase::Sim, "legacy"_id, emit("legacy_v2"), 5);
    scheduler.RegisterSystem(SimPhase::PostSim, "legacy"_id, emit("legacy_cross_phase"));

    scheduler.Tick(0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "core");
    CHECK(order[1] == "legacy_v2");

    CHECK(scheduler.UnregisterSystem("core"_id));
    CHECK_FALSE(scheduler.UnregisterSystem("core"_id));
    CHECK(scheduler.TryRegisterSystem(SimPhase::PostSim, "core"_id, emit("core_post")));

    order.clear();
    scheduler.Tick(0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "legacy_v2");
    CHECK(order[1] == "core_post");
}

TEST_CASE("system_layers: field-separated precedence and same-owner updates") {
    PhaseScheduler scheduler;
    std::vector<std::string> trace;

    const StrID sys = "layered"_id;
    const StrID owner_a = "mod.a"_id;
    const StrID owner_b = "mod.b"_id;
    const StrID owner_c = "mod.c"_id;

    const auto push = [&trace](std::string label) {
        return [&trace, label = std::move(label)](f64) { trace.push_back(label); };
    };

    scheduler.RegisterSystem(SimPhase::Sim, sys, push("base"));
    CHECK_FALSE(scheduler.SetOverride("missing"_id, owner_a, 1, {}, true));
    CHECK_FALSE(scheduler.SetOverride(sys, StrID{}, 1, {}, true));
    CHECK_FALSE(scheduler.RemoveOverride("missing"_id, owner_a));
    CHECK_FALSE(scheduler.RemoveOverride(sys, StrID{}));
    CHECK_FALSE(scheduler.RemoveOverride(sys, owner_a));

    // Replacement from a (order 10) and disable from b (order 5) are resolved independently.
    CHECK(scheduler.SetOverride(sys, owner_a, 10, push("a1"), std::nullopt));
    CHECK(scheduler.SetOverride(sys, owner_b, 5, {}, false));
    scheduler.Tick(0.0);
    CHECK(trace.empty());

    // c supplies only enabled=true at order 20.
    CHECK(scheduler.SetOverride(sys, owner_c, 20, {}, true));
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "a1");

    // Updating an owner replaces its layer instead of stacking a second one.
    CHECK(scheduler.SetOverride(sys, owner_a, 10, push("a2"), std::nullopt));
    trace.clear();
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "a2");

    // A higher-order layer inheriting both fields exposes lower-order fields (b disables).
    CHECK(scheduler.SetOverride(sys, owner_c, 30, {}, std::nullopt));
    trace.clear();
    scheduler.Tick(0.0);
    CHECK(trace.empty());

    // Removing layers rolls back field by field.
    CHECK(scheduler.SetOverride(sys, owner_c, 20, {}, true));
    CHECK(scheduler.RemoveOverride(sys, owner_c));
    trace.clear();
    scheduler.Tick(0.0);
    CHECK(trace.empty());

    CHECK(scheduler.RemoveOverride(sys, owner_a));
    trace.clear();
    scheduler.Tick(0.0);
    CHECK(trace.empty());

    CHECK(scheduler.RemoveOverride(sys, owner_b));
    CHECK_FALSE(scheduler.RemoveOverride(sys, owner_b));
    trace.clear();
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "base");
}

TEST_CASE("system_layers: order dominates owner and owner breaks field ties") {
    PhaseScheduler scheduler;
    std::vector<std::string> trace;

    const StrID sys = "tie"_id;
    const StrID owner_a = "owner.a"_id;
    const StrID owner_b = "owner.b"_id;
    const bool a_wins = owner_b < owner_a;

    const auto push = [&trace](std::string label) {
        return [&trace, label = std::move(label)](f64) { trace.push_back(label); };
    };

    scheduler.RegisterSystem(SimPhase::Sim, sys, push("base"));

    // Replacement field tie: only b supplies enabled, both supply replacement at order 7.
    CHECK(scheduler.SetOverride(sys, owner_a, 7, push("a"), std::nullopt));
    CHECK(scheduler.SetOverride(sys, owner_b, 7, push("b"), true));
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == (a_wins ? "a" : "b"));

    // Enabled field tie: neither supplies replacement, both supply enabled at order 7.
    trace.clear();
    CHECK(scheduler.SetOverride(sys, owner_a, 7, {}, false));
    CHECK(scheduler.SetOverride(sys, owner_b, 7, {}, true));
    scheduler.Tick(0.0);
    if (a_wins) {
        CHECK(trace.empty());
    } else {
        REQUIRE(trace.size() == 1u);
        CHECK(trace[0] == "base");
    }

    // Higher order wins even when its owner is lower.
    trace.clear();
    CHECK(scheduler.SetOverride(sys, owner_a, 9, {}, false));
    CHECK(scheduler.SetOverride(sys, owner_b, 8, push("b_fn"), true));
    scheduler.Tick(0.0);
    CHECK(trace.empty());

    CHECK(scheduler.SetOverride(sys, owner_a, 9, push("a_fn"), true));
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "a_fn");
}

TEST_CASE("system_layers: stateful callbacks survive disable and rollback") {
    PhaseScheduler scheduler;
    LayerProbe probe{};

    const StrID sys = "stateful"_id;
    const StrID owner = "mod.state"_id;
    const StrID blocker = "mod.block"_id;

    scheduler.RegisterSystem(SimPhase::Sim, sys, [&probe, seq = 0](f64) mutable {
        ++seq;
        ++probe.base_hits;
        probe.base_seq = seq;
    });

    scheduler.Tick(0.0);
    scheduler.Tick(0.0);
    REQUIRE(probe.base_hits == 2);
    REQUIRE(probe.base_seq == 2);

    CHECK(scheduler.SetOverride(
        sys, owner, 10,
        [&probe, seq = 0](f64) mutable {
            ++seq;
            ++probe.replacement_hits;
            probe.replacement_seq = seq;
        },
        std::nullopt));

    scheduler.Tick(0.0);
    scheduler.Tick(0.0);
    CHECK(probe.base_hits == 2);
    CHECK(probe.base_seq == 2);
    CHECK(probe.replacement_hits == 2);
    CHECK(probe.replacement_seq == 2);

    // A higher-order disable layer stops dispatch without resetting callback state.
    CHECK(scheduler.SetOverride(sys, blocker, 20, {}, false));
    scheduler.Tick(0.0);
    CHECK(probe.base_hits == 2);
    CHECK(probe.replacement_hits == 2);

    CHECK(scheduler.RemoveOverride(sys, blocker));
    scheduler.Tick(0.0);
    CHECK(probe.base_hits == 2);
    CHECK(probe.replacement_hits == 3);
    CHECK(probe.replacement_seq == 3);

    // Rollback resumes the base callback with its original mutable state.
    CHECK(scheduler.RemoveOverride(sys, owner));
    scheduler.Tick(0.0);
    CHECK(probe.base_hits == 3);
    CHECK(probe.base_seq == 3);
    CHECK(probe.replacement_hits == 3);

    // Legacy disable/enable preserves base state too.
    CHECK(scheduler.DisableSystem(sys));
    scheduler.Tick(0.0);
    CHECK(scheduler.EnableSystem(sys));
    scheduler.Tick(0.0);
    CHECK(probe.base_hits == 4);
    CHECK(probe.base_seq == 4);
}

TEST_CASE("system_layers: structural changes rejected while dispatching") {
    PhaseScheduler scheduler;
    CHECK_FALSE(scheduler.Dispatching());

    u32 first_runs = 0;
    u32 second_runs = 0;
    const StrID sys = "first"_id;
    const StrID second = "second"_id;
    const StrID existing = "mod.existing"_id;
    const StrID intruder = "mod.intruder"_id;

    scheduler.RegisterSystem(
        SimPhase::Sim, sys,
        [&](f64) {
            ++first_runs;
            CHECK(scheduler.Dispatching());
            CHECK_THROWS_AS(scheduler.Tick(0), std::logic_error);
            CHECK_FALSE(scheduler.TryRegisterSystem(SimPhase::Sim, "late"_id, [](f64) {}));
            scheduler.RegisterSystem(SimPhase::Sim, "late_void"_id, [](f64) {});
            CHECK_FALSE(scheduler.SetOverride(sys, intruder, 50, [](f64) {}, false));
            CHECK_FALSE(scheduler.RemoveOverride(sys, existing));
            CHECK_FALSE(scheduler.UnregisterSystem(sys));
            CHECK_FALSE(scheduler.DisableSystem(sys));
            CHECK_FALSE(scheduler.EnableSystem(sys));
            CHECK_FALSE(scheduler.ReplaceSystem(sys, [](f64) {}));
            CHECK_FALSE(scheduler.WrapSystem(sys, [](f64 dt, const SystemFn& next) { next(dt); }));
            CHECK_FALSE(scheduler.SetPriority(second, 99));
            scheduler.clear();
        },
        0);
    scheduler.RegisterSystem(SimPhase::Sim, second, [&](f64) { ++second_runs; }, 10);
    CHECK(scheduler.SetOverride(sys, existing, 0, {}, std::nullopt));

    scheduler.Tick(0.0);
    CHECK(first_runs == 1u);
    CHECK(second_runs == 1u);
    CHECK_FALSE(scheduler.Dispatching());

    CHECK_FALSE(scheduler.DisableSystem("late"_id));
    CHECK_FALSE(scheduler.DisableSystem("late_void"_id));
    CHECK_FALSE(scheduler.RemoveOverride(sys, intruder));
    CHECK(scheduler.RemoveOverride(sys, existing));

    scheduler.Tick(0.0);
    CHECK(first_runs == 2u);
    CHECK(second_runs == 2u);

    // Replacement callbacks are guarded as well.
    u32 replacement_runs = 0;
    CHECK(scheduler.SetOverride(
        sys, intruder, 50,
        [&](f64) {
            ++replacement_runs;
            CHECK(scheduler.Dispatching());
            CHECK_FALSE(scheduler.SetOverride(sys, intruder, 50, {}, true));
            scheduler.clear();
        },
        true));
    CHECK(scheduler.DisableSystem(second));

    scheduler.Tick(0.0);
    CHECK(replacement_runs == 1u);
    CHECK_FALSE(scheduler.Dispatching());

    CHECK(scheduler.RemoveOverride(sys, intruder));
    scheduler.Tick(0.0);
    CHECK(replacement_runs == 1u);
    CHECK(second_runs == 2u);
}

TEST_CASE("system_layers: provider detach keeps foreign layers dormant and reactivates") {
    PhaseScheduler scheduler;
    std::vector<std::string> trace;
    const StrID sys = "reactivate"_id;
    const StrID owner = "mod.foreign"_id;

    const auto push = [&trace](std::string label) {
        return [&trace, label = std::move(label)](f64) { trace.push_back(label); };
    };

    scheduler.RegisterSystem(SimPhase::Sim, sys, push("base1"));
    CHECK(scheduler.SetOverride(sys, owner, 10, push("foreign"), std::nullopt));

    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "foreign");

    // Successful detach: the foreign layer becomes dormant and does not dispatch.
    trace.clear();
    CHECK(scheduler.UnregisterSystem(sys));
    CHECK_FALSE(scheduler.UnregisterSystem(sys));
    scheduler.Tick(0.0);
    CHECK(trace.empty());

    // Failed reactivation leaves the dormant layer intact and inactive.
    CHECK_FALSE(scheduler.TryRegisterSystem(SimPhase::Count, sys, push("bad_phase")));
    CHECK_FALSE(scheduler.TryRegisterSystem(SimPhase::Sim, sys, SystemFn{}));
    scheduler.Tick(0.0);
    CHECK(trace.empty());

    // Successful reactivation reattaches the foreign override over the new base.
    CHECK(scheduler.TryRegisterSystem(SimPhase::PostSim, sys, push("base2")));
    CHECK_FALSE(scheduler.TryRegisterSystem(SimPhase::Sim, sys, push("duplicate")));
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "foreign");

    // Repeated detach and reactivation does not duplicate the dormant layer.
    trace.clear();
    CHECK(scheduler.UnregisterSystem(sys));
    CHECK(scheduler.TryRegisterSystem(SimPhase::Sim, sys, push("base3")));
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "foreign");

    // Dropping the foreign layer after reactivation exposes the restored base.
    trace.clear();
    CHECK(scheduler.RemoveOverride(sys, owner));
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "base3");
}

TEST_CASE("system_layers: owner drops layers while target is dormant without stale state") {
    PhaseScheduler scheduler;
    std::vector<std::string> trace;
    const StrID sys = "dormant"_id;
    const StrID owner_a = "mod.a"_id;
    const StrID owner_b = "mod.b"_id;

    const auto push = [&trace](std::string label) {
        return [&trace, label = std::move(label)](f64) { trace.push_back(label); };
    };

    scheduler.RegisterSystem(SimPhase::Sim, sys, push("base"));
    CHECK(scheduler.SetOverride(sys, owner_a, 20, push("a"), std::nullopt));
    CHECK(scheduler.SetOverride(sys, owner_b, 10, push("b"), std::nullopt));
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "a");

    // Detach both layers dormant, then drop the higher-order owner while detached.
    trace.clear();
    CHECK(scheduler.UnregisterSystem(sys));
    CHECK(scheduler.RemoveOverride(sys, owner_a));
    CHECK_FALSE(scheduler.RemoveOverride(sys, owner_a));
    CHECK_FALSE(scheduler.RemoveOverride("missing"_id, owner_b));
    scheduler.Tick(0.0);
    CHECK(trace.empty());

    // Reactivation uses the remaining layer with freshly compiled layer indices.
    CHECK(scheduler.TryRegisterSystem(SimPhase::Sim, sys, push("base2")));
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "b");

    // Dropping the last dormant layer erases the dormant entry; reactivation is clean.
    trace.clear();
    CHECK(scheduler.UnregisterSystem(sys));
    CHECK(scheduler.RemoveOverride(sys, owner_b));
    CHECK_FALSE(scheduler.RemoveOverride(sys, owner_b));
    CHECK(scheduler.TryRegisterSystem(SimPhase::Sim, sys, push("base3")));
    scheduler.Tick(0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "base3");
}

TEST_CASE("system_layers: set_priority reorders active systems") {
    PhaseScheduler scheduler;
    std::vector<std::string> order;
    const StrID alpha = "alpha"_id;
    const StrID beta = "beta"_id;
    const bool alpha_wins_tie = alpha < beta;

    const auto push = [&order](std::string label) {
        return [&order, label = std::move(label)](f64) { order.push_back(label); };
    };

    scheduler.RegisterSystem(SimPhase::Sim, alpha, push("a"));
    scheduler.RegisterSystem(SimPhase::Sim, beta, push("b"));
    scheduler.Tick(0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == (alpha_wins_tie ? "a" : "b"));
    CHECK(order[1] == (alpha_wins_tie ? "b" : "a"));

    order.clear();
    CHECK(scheduler.SetPriority(beta, -1));
    scheduler.Tick(0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "b");
    CHECK(order[1] == "a");

    // Equal priorities fall back to ascending system id.
    order.clear();
    CHECK(scheduler.SetPriority(alpha, -1));
    scheduler.Tick(0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == (alpha_wins_tie ? "a" : "b"));
    CHECK(order[1] == (alpha_wins_tie ? "b" : "a"));

    CHECK_FALSE(scheduler.SetPriority("missing"_id, 5));
    CHECK(scheduler.UnregisterSystem(alpha));
    CHECK_FALSE(scheduler.SetPriority(alpha, -2));

    CHECK(scheduler.TryRegisterSystem(SimPhase::Sim, alpha, push("a2"), 5));
    order.clear();
    scheduler.Tick(0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "b");
    CHECK(order[1] == "a2");

    order.clear();
    CHECK(scheduler.SetPriority(alpha, -5));
    scheduler.Tick(0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "a2");
    CHECK(order[1] == "b");
}

TEST_CASE("system_layers: stress override growth, removal, and mid-tick retirement under ASan") {
    PhaseScheduler scheduler;
    constexpr usize kSystemCount = 128u;
    constexpr usize kExtraLayers = 64u;
    std::vector<StrID> sys_ids;
    sys_ids.reserve(kSystemCount);
    std::vector<u32> base_hits(kSystemCount, 0u);
    std::vector<u32> override_hits(kSystemCount, 0u);

    // Grow m_overrides across 128 systems to force repeated reallocations while keeping cached pointers valid.
    for (usize i = 0u; i < kSystemCount; ++i) {
        const std::string sys_name = "stress.sys." + std::to_string(i);
        const StrID sid{StrView{sys_name}};
        sys_ids.push_back(sid);
        auto payload = std::make_shared<std::string>("base_" + std::to_string(i));
        REQUIRE(scheduler.TryRegisterSystem(
            SimPhase::Sim, sid,
            [&, i, payload](f64) {
                CHECK(!payload->empty());
                ++base_hits[i];
            },
            static_cast<i32>(i)));
        const std::string owner_name = "owner.init." + std::to_string(i);
        const StrID owner{StrView{owner_name}};
        auto ovr_payload = std::make_shared<std::string>("ovr_" + std::to_string(i));
        REQUIRE(scheduler.SetOverride(
            sid, owner, 10u,
            [&, i, ovr_payload](f64) {
                CHECK(!ovr_payload->empty());
                ++override_hits[i];
            },
            true));
    }

    // Grow a single system's override layer vector to force inner vector reallocations and removals.
    const StrID target = sys_ids[0];
    u32 winner_hits = 0u;
    for (usize k = 0u; k < kExtraLayers; ++k) {
        const std::string owner_name = "owner.extra." + std::to_string(k);
        const StrID owner{StrView{owner_name}};
        auto cap = std::make_shared<std::vector<int>>(16u, static_cast<int>(k));
        REQUIRE(scheduler.SetOverride(
            target, owner, 20u + static_cast<u64>(k),
            [&winner_hits, k, cap](f64) {
                CHECK(cap->front() == static_cast<int>(k));
                ++winner_hits;
            },
            true));
    }
    // Erase overrides from front/middle systems to force m_overrides vector shifts.
    for (usize i = 1u; i < kSystemCount; i += 2u) {
        const std::string owner_name = "owner.init." + std::to_string(i);
        const StrID owner{StrView{owner_name}};
        CHECK(scheduler.RemoveOverride(sys_ids[i], owner));
    }
    // Remove half of the extra layers on sys_ids[0], leaving the highest remaining layer active.
    for (usize k = 0u; k < kExtraLayers; k += 2u) {
        const std::string owner_name = "owner.extra." + std::to_string(k);
        const StrID owner{StrView{owner_name}};
        CHECK(scheduler.RemoveOverride(target, owner));
    }

    scheduler.Tick(1.0 / 60.0);
    CHECK(winner_hits == 1u);
    CHECK(base_hits[0] == 0u);
    for (usize i = 1u; i < kSystemCount; ++i) {
        if (i % 2u == 1u) {
            CHECK(base_hits[i] == 1u);
            CHECK(override_hits[i] == 0u);
        } else {
            CHECK(base_hits[i] == 0u);
            CHECK(override_hits[i] == 1u);
        }
    }

    // Mid-tick retirement: self-retiring override, shifting remaining winner in FinishTick,
    // cross-retiring a later system, and self-retiring a system holding heap captures.
    const StrID s_self = "retire.self"_id;
    const StrID s_victim = "retire.victim"_id;
    const StrID s_shift = "retire.shift"_id;
    const StrID o_low = "retire.o_low"_id;
    const StrID o_high = "retire.o_high"_id;
    u32 self_runs = 0u;
    u32 victim_runs = 0u;
    u32 shift_high_runs = 0u;
    u32 shift_base_runs = 0u;

    REQUIRE(scheduler.TryRegisterSystem(SimPhase::PostSim, s_self, [&](f64) { ++self_runs; }, 1));
    REQUIRE(scheduler.SetOverride(
        s_self, o_high, 100u,
        [&, keep = std::make_shared<std::string>("alive")](f64) {
            ++self_runs;
            scheduler.RetireOverride(s_self, o_high);
            scheduler.RetireOverride(s_shift, o_low);
            scheduler.RetireSystem(s_victim);
            CHECK(*keep == "alive");
        },
        true));
    REQUIRE(scheduler.TryRegisterSystem(SimPhase::PostSim, s_victim, [&](f64) { ++victim_runs; }, 2));
    REQUIRE(scheduler.TryRegisterSystem(SimPhase::PostSim, s_shift, [&](f64) { ++shift_base_runs; }, 3));
    REQUIRE(scheduler.SetOverride(s_shift, o_low, 10u, [](f64) {}, true));
    REQUIRE(scheduler.SetOverride(
        s_shift, o_high, 50u,
        [&, keep = std::make_shared<std::string>("shift_high")](f64) {
            CHECK(*keep == "shift_high");
            ++shift_high_runs;
        },
        true));

    scheduler.Tick(1.0 / 60.0);
    CHECK(self_runs == 1u);
    CHECK(victim_runs == 0u);
    CHECK(shift_high_runs == 1u);
    CHECK(shift_base_runs == 0u);
    CHECK_FALSE(scheduler.HasSystem(s_victim));

    // Next tick verifies FinishTick re-resolved s_shift after erasing o_low from layers[0].
    scheduler.Tick(1.0 / 60.0);
    CHECK(self_runs == 2u);
    CHECK(shift_high_runs == 2u);
    CHECK(shift_base_runs == 0u);

    // Exception thrown mid-tick after retirement still runs FinishTick cleanly.
    const StrID s_throw = "retire.throw"_id;
    REQUIRE(scheduler.TryRegisterSystem(
        SimPhase::PreSim, s_throw,
        [&](f64) {
            scheduler.RetireSystem(s_throw);
            throw std::runtime_error("boom");
        },
        0));
    CHECK_THROWS_AS(scheduler.Tick(1.0 / 60.0), std::runtime_error);
    CHECK_FALSE(scheduler.Dispatching());
    CHECK_FALSE(scheduler.HasSystem(s_throw));
    scheduler.Tick(1.0 / 60.0);
    CHECK(shift_high_runs == 3u);
}

} // namespace
