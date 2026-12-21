#include <engine/sim/scheduler.hpp>

#include <doctest/doctest.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace system_layers_test {

using engine::i32;

struct LayerProbe {
    i32 base_hits = 0;
    i32 base_seq = 0;
    i32 replacement_hits = 0;
    i32 replacement_seq = 0;
};

} // namespace system_layers_test

namespace {

using namespace engine::sim;
using namespace engine::core::literals;
using namespace engine::types;
using namespace system_layers_test;

TEST_CASE("system_layers: duplicate registration rejected across phases") {
    PhaseScheduler scheduler;
    entt::registry registry;
    std::vector<std::string> order;

    const auto emit = [&order](std::string label) {
        return [&order, label = std::move(label)](entt::registry&, f64) { order.push_back(label); };
    };

    CHECK(scheduler.try_register_system(SimPhase::Sim, "core"_id, emit("core")));
    CHECK_FALSE(scheduler.try_register_system(SimPhase::Sim, "core"_id, emit("core_duplicate")));
    CHECK_FALSE(scheduler.try_register_system(SimPhase::PostSim, "core"_id, emit("core_cross_phase")));
    CHECK_FALSE(scheduler.try_register_system(SimPhase::Count, "bad_phase"_id, emit("bad_phase")));
    CHECK_FALSE(scheduler.try_register_system(SimPhase::Sim, "no_fn"_id, SystemFn{}));
    CHECK_FALSE(scheduler.try_register_system(SimPhase::Sim, StrId{}, emit("empty_id")));

    // Legacy registration updates a system in its own phase but rejects another phase.
    scheduler.register_system(SimPhase::Sim, "legacy"_id, emit("legacy_v1"), 5);
    scheduler.register_system(SimPhase::Sim, "legacy"_id, emit("legacy_v2"), 5);
    scheduler.register_system(SimPhase::PostSim, "legacy"_id, emit("legacy_cross_phase"));

    scheduler.tick(registry, 0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "core");
    CHECK(order[1] == "legacy_v2");

    CHECK(scheduler.unregister_system("core"_id));
    CHECK_FALSE(scheduler.unregister_system("core"_id));
    CHECK(scheduler.try_register_system(SimPhase::PostSim, "core"_id, emit("core_post")));

    order.clear();
    scheduler.tick(registry, 0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "legacy_v2");
    CHECK(order[1] == "core_post");
}

TEST_CASE("system_layers: field-separated precedence and same-owner updates") {
    PhaseScheduler scheduler;
    entt::registry registry;
    std::vector<std::string> trace;

    const StrId sys = "layered"_id;
    const StrId owner_a = "mod.a"_id;
    const StrId owner_b = "mod.b"_id;
    const StrId owner_c = "mod.c"_id;

    const auto push = [&trace](std::string label) {
        return [&trace, label = std::move(label)](entt::registry&, f64) { trace.push_back(label); };
    };

    scheduler.register_system(SimPhase::Sim, sys, push("base"));
    CHECK_FALSE(scheduler.set_override("missing"_id, owner_a, 1, {}, true));
    CHECK_FALSE(scheduler.set_override(sys, StrId{}, 1, {}, true));
    CHECK_FALSE(scheduler.remove_override("missing"_id, owner_a));
    CHECK_FALSE(scheduler.remove_override(sys, StrId{}));
    CHECK_FALSE(scheduler.remove_override(sys, owner_a));

    // Replacement from a (order 10) and disable from b (order 5) are resolved independently.
    CHECK(scheduler.set_override(sys, owner_a, 10, push("a1"), std::nullopt));
    CHECK(scheduler.set_override(sys, owner_b, 5, {}, false));
    scheduler.tick(registry, 0.0);
    CHECK(trace.empty());

    // c supplies only enabled=true at order 20.
    CHECK(scheduler.set_override(sys, owner_c, 20, {}, true));
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "a1");

    // Updating an owner replaces its layer instead of stacking a second one.
    CHECK(scheduler.set_override(sys, owner_a, 10, push("a2"), std::nullopt));
    trace.clear();
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "a2");

    // A higher-order layer inheriting both fields exposes lower-order fields (b disables).
    CHECK(scheduler.set_override(sys, owner_c, 30, {}, std::nullopt));
    trace.clear();
    scheduler.tick(registry, 0.0);
    CHECK(trace.empty());

    // Removing layers rolls back field by field.
    CHECK(scheduler.set_override(sys, owner_c, 20, {}, true));
    CHECK(scheduler.remove_override(sys, owner_c));
    trace.clear();
    scheduler.tick(registry, 0.0);
    CHECK(trace.empty());

    CHECK(scheduler.remove_override(sys, owner_a));
    trace.clear();
    scheduler.tick(registry, 0.0);
    CHECK(trace.empty());

    CHECK(scheduler.remove_override(sys, owner_b));
    CHECK_FALSE(scheduler.remove_override(sys, owner_b));
    trace.clear();
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "base");
}

TEST_CASE("system_layers: order dominates owner and owner breaks field ties") {
    PhaseScheduler scheduler;
    entt::registry registry;
    std::vector<std::string> trace;

    const StrId sys = "tie"_id;
    const StrId owner_a = "owner.a"_id;
    const StrId owner_b = "owner.b"_id;
    const bool a_wins = owner_b < owner_a;

    const auto push = [&trace](std::string label) {
        return [&trace, label = std::move(label)](entt::registry&, f64) { trace.push_back(label); };
    };

    scheduler.register_system(SimPhase::Sim, sys, push("base"));

    // Replacement field tie: only b supplies enabled, both supply replacement at order 7.
    CHECK(scheduler.set_override(sys, owner_a, 7, push("a"), std::nullopt));
    CHECK(scheduler.set_override(sys, owner_b, 7, push("b"), true));
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == (a_wins ? "a" : "b"));

    // Enabled field tie: neither supplies replacement, both supply enabled at order 7.
    trace.clear();
    CHECK(scheduler.set_override(sys, owner_a, 7, {}, false));
    CHECK(scheduler.set_override(sys, owner_b, 7, {}, true));
    scheduler.tick(registry, 0.0);
    if (a_wins) {
        CHECK(trace.empty());
    } else {
        REQUIRE(trace.size() == 1u);
        CHECK(trace[0] == "base");
    }

    // Higher order wins even when its owner is lower.
    trace.clear();
    CHECK(scheduler.set_override(sys, owner_a, 9, {}, false));
    CHECK(scheduler.set_override(sys, owner_b, 8, push("b_fn"), true));
    scheduler.tick(registry, 0.0);
    CHECK(trace.empty());

    CHECK(scheduler.set_override(sys, owner_a, 9, push("a_fn"), true));
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "a_fn");
}

TEST_CASE("system_layers: stateful callbacks survive disable and rollback") {
    PhaseScheduler scheduler;
    entt::registry registry;
    const entt::entity entity = registry.create();
    registry.emplace<LayerProbe>(entity);

    const StrId sys = "stateful"_id;
    const StrId owner = "mod.state"_id;
    const StrId blocker = "mod.block"_id;

    scheduler.register_system(SimPhase::Sim, sys, [entity, seq = 0](entt::registry& r, f64) mutable {
        ++seq;
        auto& probe = r.get<LayerProbe>(entity);
        ++probe.base_hits;
        probe.base_seq = seq;
    });

    scheduler.tick(registry, 0.0);
    scheduler.tick(registry, 0.0);
    {
        auto& probe = registry.get<LayerProbe>(entity);
        REQUIRE(probe.base_hits == 2);
        REQUIRE(probe.base_seq == 2);
    }

    CHECK(scheduler.set_override(
        sys, owner, 10,
        [entity, seq = 0](entt::registry& r, f64) mutable {
            ++seq;
            auto& probe = r.get<LayerProbe>(entity);
            ++probe.replacement_hits;
            probe.replacement_seq = seq;
        },
        std::nullopt));

    scheduler.tick(registry, 0.0);
    scheduler.tick(registry, 0.0);
    {
        auto& probe = registry.get<LayerProbe>(entity);
        CHECK(probe.base_hits == 2);
        CHECK(probe.base_seq == 2);
        CHECK(probe.replacement_hits == 2);
        CHECK(probe.replacement_seq == 2);
    }

    // A higher-order disable layer stops dispatch without resetting callback state.
    CHECK(scheduler.set_override(sys, blocker, 20, {}, false));
    scheduler.tick(registry, 0.0);
    {
        auto& probe = registry.get<LayerProbe>(entity);
        CHECK(probe.base_hits == 2);
        CHECK(probe.replacement_hits == 2);
    }

    CHECK(scheduler.remove_override(sys, blocker));
    scheduler.tick(registry, 0.0);
    {
        auto& probe = registry.get<LayerProbe>(entity);
        CHECK(probe.base_hits == 2);
        CHECK(probe.replacement_hits == 3);
        CHECK(probe.replacement_seq == 3);
    }

    // Rollback resumes the base callback with its original mutable state.
    CHECK(scheduler.remove_override(sys, owner));
    scheduler.tick(registry, 0.0);
    {
        auto& probe = registry.get<LayerProbe>(entity);
        CHECK(probe.base_hits == 3);
        CHECK(probe.base_seq == 3);
        CHECK(probe.replacement_hits == 3);
    }

    // Legacy disable/enable preserves base state too.
    CHECK(scheduler.disable_system(sys));
    scheduler.tick(registry, 0.0);
    CHECK(scheduler.enable_system(sys));
    scheduler.tick(registry, 0.0);
    {
        auto& probe = registry.get<LayerProbe>(entity);
        CHECK(probe.base_hits == 4);
        CHECK(probe.base_seq == 4);
    }
}

TEST_CASE("system_layers: structural changes rejected while dispatching") {
    PhaseScheduler scheduler;
    entt::registry registry;
    CHECK_FALSE(scheduler.dispatching());

    u32 first_runs = 0;
    u32 second_runs = 0;
    const StrId sys = "first"_id;
    const StrId second = "second"_id;
    const StrId existing = "mod.existing"_id;
    const StrId intruder = "mod.intruder"_id;

    scheduler.register_system(
        SimPhase::Sim, sys,
        [&](entt::registry&, f64) {
            ++first_runs;
            CHECK(scheduler.dispatching());
            CHECK_THROWS_AS(scheduler.tick(registry, 0), std::logic_error);
            CHECK_FALSE(scheduler.try_register_system(SimPhase::Sim, "late"_id, [](entt::registry&, f64) {}));
            scheduler.register_system(SimPhase::Sim, "late_void"_id, [](entt::registry&, f64) {});
            CHECK_FALSE(scheduler.set_override(sys, intruder, 50, [](entt::registry&, f64) {}, false));
            CHECK_FALSE(scheduler.remove_override(sys, existing));
            CHECK_FALSE(scheduler.unregister_system(sys));
            CHECK_FALSE(scheduler.disable_system(sys));
            CHECK_FALSE(scheduler.enable_system(sys));
            CHECK_FALSE(scheduler.replace_system(sys, [](entt::registry&, f64) {}));
            CHECK_FALSE(
                scheduler.wrap_system(sys, [](entt::registry& r, f64 dt, const SystemFn& next) { next(r, dt); }));
            CHECK_FALSE(scheduler.set_priority(second, 99));
            scheduler.clear();
        },
        0);
    scheduler.register_system(SimPhase::Sim, second, [&](entt::registry&, f64) { ++second_runs; }, 10);
    CHECK(scheduler.set_override(sys, existing, 0, {}, std::nullopt));

    scheduler.tick(registry, 0.0);
    CHECK(first_runs == 1u);
    CHECK(second_runs == 1u);
    CHECK_FALSE(scheduler.dispatching());

    CHECK_FALSE(scheduler.disable_system("late"_id));
    CHECK_FALSE(scheduler.disable_system("late_void"_id));
    CHECK_FALSE(scheduler.remove_override(sys, intruder));
    CHECK(scheduler.remove_override(sys, existing));

    scheduler.tick(registry, 0.0);
    CHECK(first_runs == 2u);
    CHECK(second_runs == 2u);

    // Replacement callbacks are guarded as well.
    u32 replacement_runs = 0;
    CHECK(scheduler.set_override(
        sys, intruder, 50,
        [&](entt::registry&, f64) {
            ++replacement_runs;
            CHECK(scheduler.dispatching());
            CHECK_FALSE(scheduler.set_override(sys, intruder, 50, {}, true));
            scheduler.clear();
        },
        true));
    CHECK(scheduler.disable_system(second));

    scheduler.tick(registry, 0.0);
    CHECK(replacement_runs == 1u);
    CHECK_FALSE(scheduler.dispatching());

    CHECK(scheduler.remove_override(sys, intruder));
    scheduler.tick(registry, 0.0);
    CHECK(replacement_runs == 1u);
    CHECK(second_runs == 2u);
}

TEST_CASE("system_layers: provider detach keeps foreign layers dormant and reactivates") {
    PhaseScheduler scheduler;
    entt::registry registry;
    std::vector<std::string> trace;
    const StrId sys = "reactivate"_id;
    const StrId owner = "mod.foreign"_id;

    const auto push = [&trace](std::string label) {
        return [&trace, label = std::move(label)](entt::registry&, f64) { trace.push_back(label); };
    };

    scheduler.register_system(SimPhase::Sim, sys, push("base1"));
    CHECK(scheduler.set_override(sys, owner, 10, push("foreign"), std::nullopt));

    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "foreign");

    // Successful detach: the foreign layer becomes dormant and does not dispatch.
    trace.clear();
    CHECK(scheduler.unregister_system(sys));
    CHECK_FALSE(scheduler.unregister_system(sys));
    scheduler.tick(registry, 0.0);
    CHECK(trace.empty());

    // Failed reactivation leaves the dormant layer intact and inactive.
    CHECK_FALSE(scheduler.try_register_system(SimPhase::Count, sys, push("bad_phase")));
    CHECK_FALSE(scheduler.try_register_system(SimPhase::Sim, sys, SystemFn{}));
    scheduler.tick(registry, 0.0);
    CHECK(trace.empty());

    // Successful reactivation reattaches the foreign override over the new base.
    CHECK(scheduler.try_register_system(SimPhase::PostSim, sys, push("base2")));
    CHECK_FALSE(scheduler.try_register_system(SimPhase::Sim, sys, push("duplicate")));
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "foreign");

    // Repeated detach and reactivation does not duplicate the dormant layer.
    trace.clear();
    CHECK(scheduler.unregister_system(sys));
    CHECK(scheduler.try_register_system(SimPhase::Sim, sys, push("base3")));
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "foreign");

    // Dropping the foreign layer after reactivation exposes the restored base.
    trace.clear();
    CHECK(scheduler.remove_override(sys, owner));
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "base3");
}

TEST_CASE("system_layers: owner drops layers while target is dormant without stale state") {
    PhaseScheduler scheduler;
    entt::registry registry;
    std::vector<std::string> trace;
    const StrId sys = "dormant"_id;
    const StrId owner_a = "mod.a"_id;
    const StrId owner_b = "mod.b"_id;

    const auto push = [&trace](std::string label) {
        return [&trace, label = std::move(label)](entt::registry&, f64) { trace.push_back(label); };
    };

    scheduler.register_system(SimPhase::Sim, sys, push("base"));
    CHECK(scheduler.set_override(sys, owner_a, 20, push("a"), std::nullopt));
    CHECK(scheduler.set_override(sys, owner_b, 10, push("b"), std::nullopt));
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "a");

    // Detach both layers dormant, then drop the higher-order owner while detached.
    trace.clear();
    CHECK(scheduler.unregister_system(sys));
    CHECK(scheduler.remove_override(sys, owner_a));
    CHECK_FALSE(scheduler.remove_override(sys, owner_a));
    CHECK_FALSE(scheduler.remove_override("missing"_id, owner_b));
    scheduler.tick(registry, 0.0);
    CHECK(trace.empty());

    // Reactivation uses the remaining layer with freshly compiled layer indices.
    CHECK(scheduler.try_register_system(SimPhase::Sim, sys, push("base2")));
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "b");

    // Dropping the last dormant layer erases the dormant entry; reactivation is clean.
    trace.clear();
    CHECK(scheduler.unregister_system(sys));
    CHECK(scheduler.remove_override(sys, owner_b));
    CHECK_FALSE(scheduler.remove_override(sys, owner_b));
    CHECK(scheduler.try_register_system(SimPhase::Sim, sys, push("base3")));
    scheduler.tick(registry, 0.0);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "base3");
}

TEST_CASE("system_layers: set_priority reorders active systems") {
    PhaseScheduler scheduler;
    entt::registry registry;
    std::vector<std::string> order;
    const StrId alpha = "alpha"_id;
    const StrId beta = "beta"_id;
    const bool alpha_wins_tie = alpha < beta;

    const auto push = [&order](std::string label) {
        return [&order, label = std::move(label)](entt::registry&, f64) { order.push_back(label); };
    };

    scheduler.register_system(SimPhase::Sim, alpha, push("a"));
    scheduler.register_system(SimPhase::Sim, beta, push("b"));
    scheduler.tick(registry, 0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == (alpha_wins_tie ? "a" : "b"));
    CHECK(order[1] == (alpha_wins_tie ? "b" : "a"));

    order.clear();
    CHECK(scheduler.set_priority(beta, -1));
    scheduler.tick(registry, 0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "b");
    CHECK(order[1] == "a");

    // Equal priorities fall back to ascending system id.
    order.clear();
    CHECK(scheduler.set_priority(alpha, -1));
    scheduler.tick(registry, 0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == (alpha_wins_tie ? "a" : "b"));
    CHECK(order[1] == (alpha_wins_tie ? "b" : "a"));

    CHECK_FALSE(scheduler.set_priority("missing"_id, 5));
    CHECK(scheduler.unregister_system(alpha));
    CHECK_FALSE(scheduler.set_priority(alpha, -2));

    CHECK(scheduler.try_register_system(SimPhase::Sim, alpha, push("a2"), 5));
    order.clear();
    scheduler.tick(registry, 0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "b");
    CHECK(order[1] == "a2");

    order.clear();
    CHECK(scheduler.set_priority(alpha, -5));
    scheduler.tick(registry, 0.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == "a2");
    CHECK(order[1] == "b");
}

} // namespace
