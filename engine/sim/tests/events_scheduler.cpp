#include <engine/core/jobs.hpp>
#include <engine/sim/world.hpp>

#include <atomic>
#include <doctest/doctest.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace events_scheduler_test {

using engine::i32;
using engine::u32;
using engine::core::Str;
using engine::sim::ConnectionGroup;
using engine::sim::EventSubscription;

struct SpawnRequestEvent {
    u32 count = 0;
};

struct DamageContext {
    i32 amount = 100;
    std::vector<Str> trace;
};

struct CompA {
    i32 v = 0;
};
struct CompB {
    i32 v = 0;
};
struct CompC {
    i32 v = 0;
};

struct CrossEvent {
    i32 value = 0;
};

struct DormantEvent {
    i32 value = 0;
};

struct RawCallbackEvent {
    i32 value = 0;
};

struct CrossProbe {
    std::vector<i32> seen;
    void on_event(const CrossEvent& ev) { seen.push_back(ev.value); }
};

struct NewTriggerEvent {
    i32 value = 0;
};

struct DirectGroupProbe {
    ConnectionGroup* group = nullptr;
    std::vector<i32> seen;
    void on_event(const CrossEvent& ev) {
        seen.push_back(ev.value);
        if (group != nullptr) group->disconnect_all();
    }
};

struct DirectPeerProbe {
    std::vector<i32> seen;
    void on_event(const CrossEvent& ev) { seen.push_back(ev.value); }
};

struct DirectSelfReleaseProbe {
    EventSubscription* connection = nullptr;
    std::vector<i32> seen;
    void on_event(const CrossEvent& ev) {
        seen.push_back(ev.value);
        if (connection != nullptr) connection->reset();
    }
};

void sys_write_a(entt::view<entt::get_t<CompA>> view) {
    for (const entt::entity e : view) {
        view.get<CompA>(e).v += 10;
    }
}

void sys_write_b(entt::view<entt::get_t<CompB>> view) {
    for (const entt::entity e : view) {
        view.get<CompB>(e).v += 20;
    }
}

void sys_combine_ab_into_c(entt::view<entt::get_t<const CompA, const CompB, CompC>> view) {
    for (const entt::entity e : view) {
        view.get<CompC>(e).v = view.get<const CompA>(e).v + view.get<const CompB>(e).v;
    }
}

} // namespace events_scheduler_test

namespace {

using namespace engine::sim;
using namespace engine::core::literals;
using namespace events_scheduler_test;

TEST_CASE("events_scheduler: test_deferred_events_and_no_reentrancy") {
    SimWorld world;
    auto& reg = world.registry();
    auto& events = world.events();

    u32 flush_calls = 0;
    events.subscribe<SpawnRequestEvent>([&](const SpawnRequestEvent& ev) {
        ++flush_calls;
        for (u32 i = 0; i < ev.count; ++i) {
            const entt::entity e = reg.create();
            reg.emplace<Transform>(e);
        }
        // Re-entrant enqueue must defer to the NEXT flush, never invalidate current flush!
        if (ev.count == 2) {
            events.enqueue(SpawnRequestEvent{1});
        }
    });

    events.enqueue(SpawnRequestEvent{2});
    REQUIRE_MESSAGE(flush_calls == 0u, "deferred event fired before flush");

    events.flush();
    REQUIRE_MESSAGE(flush_calls == 1u, "re-entrant event fired in same flush instead of deferring");
    REQUIRE_MESSAGE(reg.view<Transform>().size() == 2u, "first flush entity spawn count mismatch");

    events.flush();
    REQUIRE_MESSAGE(flush_calls == 2u, "deferred re-entrant event did not fire on second flush");
    REQUIRE_MESSAGE(reg.view<Transform>().size() == 3u, "second flush entity spawn count mismatch");
}

TEST_CASE("events_scheduler: test_rule_pipeline_priority_and_cancel") {
    SimWorld world;
    auto& pipe = world.rules().get_or_create<DamageContext>("damage_calc"_id);

    pipe.add_rule("base_resolve"_id, RuleStage::Resolve, 10, [](DamageContext& ctx, bool&) {
        ctx.trace.emplace_back("resolve");
        ctx.amount *= 2;
    });
    pipe.add_rule("after_log"_id, RuleStage::After, 0,
                  [](DamageContext& ctx, bool&) { ctx.trace.emplace_back("after"); });
    pipe.add_rule("before_buff"_id, RuleStage::Before, 5, [](DamageContext& ctx, bool&) {
        ctx.trace.emplace_back("before_5");
        ctx.amount += 50;
    });

    DamageContext ctx{};
    REQUIRE_MESSAGE(pipe.execute(ctx), "pipeline should not be cancelled");
    REQUIRE_MESSAGE(ctx.amount == 300, "pipeline amount mismatch");
    REQUIRE_MESSAGE(
        (ctx.trace.size() == 3u && ctx.trace[0] == "before_5" && ctx.trace[1] == "resolve" && ctx.trace[2] == "after"),
        "pipeline stage order mismatch");

    // Add a higher-priority Before rule that cancels Resolve
    pipe.add_rule("invincible_cancel"_id, RuleStage::Before, 1, [](DamageContext& ctx_in, bool& cancelled) {
        ctx_in.trace.emplace_back("cancel_1");
        ctx_in.amount = 0;
        cancelled = true;
    });

    DamageContext ctx2{};
    REQUIRE_MESSAGE(!pipe.execute(ctx2), "pipeline should report cancelled");
    REQUIRE_MESSAGE(ctx2.amount == 0, "cancelled pipeline still applied damage");
    REQUIRE_MESSAGE((ctx2.trace.size() == 2u && ctx2.trace[0] == "cancel_1" && ctx2.trace[1] == "after"),
                    "cancelled pipeline did not skip Before/Resolve and run After");
}

TEST_CASE("events_scheduler: test_connection_group_cleanup") {
    SimWorld world;
    auto& reg = world.registry();

    struct Observer {
        u32 constructs = 0;
        u32 destroys = 0;
        void on_add(entt::registry&, entt::entity) { ++constructs; }
        void on_rem(entt::registry&, entt::entity) { ++destroys; }
    } obs;

    ConnectionGroup group;
    group.add(reg.on_construct<Transform>().connect<&Observer::on_add>(obs));
    group.add(reg.on_destroy<Transform>().connect<&Observer::on_rem>(obs));

    const entt::entity e1 = reg.create();
    reg.emplace<Transform>(e1);
    reg.destroy(e1);
    REQUIRE_MESSAGE((obs.constructs == 1u && obs.destroys == 1u), "ConnectionGroup observer did not fire");

    group.disconnect_all();
    const entt::entity e2 = reg.create();
    reg.emplace<Transform>(e2);
    reg.destroy(e2);
    REQUIRE_MESSAGE((obs.constructs == 1u && obs.destroys == 1u), "ConnectionGroup did not disconnect observers");
}

TEST_CASE("events_scheduler: test_phase_scheduler_and_organizer_waves") {
    SimWorld world;
    auto& sched = world.scheduler();
    std::vector<Str> order;

    sched.register_system(SimPhase::PreSim, "pre"_id, [&](entt::registry&, f64) { order.emplace_back("pre"); });
    sched.register_system(SimPhase::Sim, "sim_a"_id, [&](entt::registry&, f64) { order.emplace_back("sim_a"); }, 10);
    sched.register_system(SimPhase::Sim, "sim_b"_id, [&](entt::registry&, f64) { order.emplace_back("sim_b"); }, 20);
    sched.register_system(SimPhase::PostSim, "post"_id, [&](entt::registry&, f64) { order.emplace_back("post"); });

    // Replaceable System Registry: disable, replace, wrap
    REQUIRE_MESSAGE(sched.disable_system("sim_b"_id), "disable_system failed");
    REQUIRE_MESSAGE(
        sched.replace_system("sim_a"_id, [&](entt::registry&, f64) { order.emplace_back("sim_a_replaced"); }),
        "replace_system failed");
    REQUIRE_MESSAGE(sched.wrap_system("post"_id,
                                      [&](entt::registry& r, f64 dt, const SystemFn& next) {
                                          order.emplace_back("post_before");
                                          next(r, dt);
                                          order.emplace_back("post_after");
                                      }),
                    "wrap_system failed");

    world.tick(1.0 / 60.0);
    REQUIRE_MESSAGE((order.size() == 5u && order[0] == "pre" && order[1] == "sim_a_replaced" &&
                     order[2] == "post_before" && order[3] == "post" && order[4] == "post_after"),
                    "PhaseScheduler execution/replace/wrap order mismatch");

    // entt::organizer parallel wave execution on JobSystem (TSan-clean!)
    engine::core::JobSystem jobs{4};
    auto& reg = world.registry();
    constexpr usize kEntities = 1000;
    for (usize i = 0; i < kEntities; ++i) {
        const entt::entity e = reg.create();
        reg.emplace<CompA>(e, CompA{1});
        reg.emplace<CompB>(e, CompB{2});
        reg.emplace<CompC>(e, CompC{0});
    }

    entt::organizer org;
    org.emplace<&sys_write_a>("write_a");
    org.emplace<&sys_write_b>("write_b");
    org.emplace<&sys_combine_ab_into_c>("combine_ab_into_c");

    // Wave 1: write_a + write_b in parallel; Wave 2: combine_ab_into_c after both complete!
    const u32 waves = PhaseScheduler::execute_organizer_waves(org, reg, jobs);
    REQUIRE_MESSAGE(waves == 2u, "expected exactly 2 organizer dependency waves");

    auto view = reg.view<const CompC>();
    REQUIRE_MESSAGE(view.size() == kEntities, "CompC view size mismatch");
    for (const entt::entity e : view) {
        REQUIRE_MESSAGE(view.get<const CompC>(e).v == 33,
                        "organizer parallel wave output mismatch (expected 11+22=33)");
    }
}

TEST_CASE("events_scheduler: event_bus_and_queue_share_ordered_queue") {
    SimWorld world;
    std::vector<i32> ordered;
    auto sub_bus =
        world.event_bus().subscribe<CrossEvent>([&](const CrossEvent& ev) { ordered.push_back(ev.value * 10 + 1); });
    auto sub_queue =
        world.events().subscribe<CrossEvent>([&](const CrossEvent& ev) { ordered.push_back(ev.value * 10 + 2); });
    CrossProbe scoped_probe;
    ConnectionGroup group;
    world.event_bus().connect_scoped<CrossEvent, &CrossProbe::on_event>(group, scoped_probe);
    CrossProbe direct_probe;
    auto direct = world.event_bus().connect<CrossEvent, &CrossProbe::on_event>(direct_probe);
    CHECK(direct.active());

    world.events().enqueue(CrossEvent{1});
    world.event_bus().flush();
    world.event_bus().emit<CrossEvent>(CrossEvent{2});
    world.events().flush();
    world.event_bus().trigger<CrossEvent>(CrossEvent{3});
    CHECK(ordered == std::vector<i32>{11, 12, 21, 22, 31, 32});
    CHECK(scoped_probe.seen == std::vector<i32>{1, 2, 3});
    CHECK(direct_probe.seen == std::vector<i32>{1, 2, 3});

    world.event_bus().disconnect<CrossEvent, &CrossProbe::on_event>(direct_probe);
    CHECK_FALSE(direct.active());
    ordered.clear();
    world.event_bus().trigger<CrossEvent>(CrossEvent{4});
    CHECK(ordered == std::vector<i32>{41, 42});
    CHECK(direct_probe.seen == std::vector<i32>{1, 2, 3});

    group.disconnect_all();
    world.event_bus().trigger<CrossEvent>(CrossEvent{5});
    CHECK(scoped_probe.seen == std::vector<i32>{1, 2, 3, 4});
    CHECK(ordered == std::vector<i32>{41, 42, 51, 52});
    (void)sub_bus;
    (void)sub_queue;
    (void)direct;
}

TEST_CASE("events_scheduler: event_subscription_lifetime_tracks_queue") {
    EventQueue queue;
    EventSubscription sub;
    EventSubscription direct;
    CrossProbe probe;
    i32 fired = 0;
    {
        EventBus bus{queue};
        sub = bus.subscribe<CrossEvent>([&](const CrossEvent&) { ++fired; });
        direct = bus.connect<CrossEvent, &CrossProbe::on_event>(probe);
        CHECK(queue.subscription_count() == 2u);
    }
    CHECK(queue.subscription_count() == 2u);
    CHECK(sub.active());
    CHECK(direct.active());
    queue.trigger<CrossEvent>(CrossEvent{1});
    CHECK(fired == 1);
    CHECK(probe.seen == std::vector<i32>{1});

    sub.reset();
    CHECK(queue.subscription_count() == 1u);
    queue.trigger<CrossEvent>(CrossEvent{2});
    CHECK(fired == 1);
    CHECK(probe.seen == std::vector<i32>{1, 2});
    direct.reset();
    CHECK(queue.subscription_count() == 0u);
    queue.trigger<CrossEvent>(CrossEvent{3});
    CHECK(probe.seen == std::vector<i32>{1, 2});

    EventSubscription stale_callable;
    EventSubscription stale_direct;
    CrossProbe stale_probe;
    {
        EventQueue ephemeral;
        {
            EventBus bus{ephemeral};
            stale_callable = bus.subscribe<CrossEvent>([](const CrossEvent&) {});
            stale_direct = bus.connect<CrossEvent, &CrossProbe::on_event>(stale_probe);
            CHECK(ephemeral.subscription_count() == 2u);
        }
        CHECK(stale_callable.active());
        CHECK(stale_direct.active());
        stale_callable.reset();
        stale_direct.reset();
        CHECK(ephemeral.subscription_count() == 0u);
    }
    CHECK_FALSE(stale_callable.active());
    CHECK_FALSE(stale_direct.active());
    stale_callable.reset();
    stale_direct.reset();

    EventSubscription dangling;
    CrossProbe dangling_probe;
    {
        EventQueue temp;
        {
            EventBus bus{temp};
            dangling = bus.connect<CrossEvent, &CrossProbe::on_event>(dangling_probe);
        }
        CHECK(dangling.active());
        CHECK(temp.subscription_count() == 1u);
    }
    CHECK_FALSE(dangling.active());
    dangling.reset();
}

TEST_CASE("events_scheduler: dormant_event_type_enqueue_defers_to_next_barrier") {
    SimWorld world;
    std::vector<i32> first_seen;
    std::vector<i32> dormant_seen;
    auto first_sub = world.event_bus().subscribe<CrossEvent>([&](const CrossEvent& ev) {
        first_seen.push_back(ev.value);
        if (ev.value != 1) return;
        world.event_bus().emit<DormantEvent>(DormantEvent{7});
        world.events().enqueue(CrossEvent{2});
    });
    world.events().enqueue(CrossEvent{1});
    world.events().flush();
    CHECK(first_seen == std::vector<i32>{1});

    auto dormant_sub =
        world.event_bus().subscribe<DormantEvent>([&](const DormantEvent& ev) { dormant_seen.push_back(ev.value); });
    world.events().flush();
    CHECK(first_seen == std::vector<i32>{1, 2});
    CHECK(dormant_seen == std::vector<i32>{7});
    (void)first_sub;
    (void)dormant_sub;
}

TEST_CASE("events_scheduler: callback_subscribe_and_trigger_new_event") {
    EventQueue queue;
    std::vector<i32> seen;
    EventQueue::SubscriptionId added = EventQueue::kInvalidSubscription;
    queue.subscribe<RawCallbackEvent>([&](const RawCallbackEvent&) {
        added = queue.subscribe<NewTriggerEvent>([&](const NewTriggerEvent& ev) { seen.push_back(ev.value); });
        queue.trigger<NewTriggerEvent>(NewTriggerEvent{5});
    });
    queue.enqueue(RawCallbackEvent{1});
    queue.flush();
    CHECK(seen == std::vector<i32>{5});
    REQUIRE(added != EventQueue::kInvalidSubscription);
    queue.trigger<NewTriggerEvent>(NewTriggerEvent{7});
    CHECK(seen == std::vector<i32>{5, 7});
    CHECK(queue.unsubscribe(added));
}

TEST_CASE("events_scheduler: handler_throw_preserves_later_undispatched_events") {
    struct Burst {
        i32 value = 0;
    };
    struct Other {
        i32 value = 0;
    };

    EventQueue queue;
    std::vector<i32> seen;
    queue.subscribe<Burst>([&](const Burst& ev) {
        seen.push_back(ev.value);
        if (ev.value == 1) throw std::runtime_error("handler failure");
    });
    queue.subscribe<Other>([&](const Other& ev) { seen.push_back(ev.value); });

    queue.enqueue(Burst{1});
    queue.enqueue(Burst{2});
    queue.enqueue(Other{10});
    CHECK_THROWS_AS(queue.flush(), std::runtime_error);
    CHECK_FALSE(queue.dispatching());
    CHECK(seen == std::vector<i32>{1});

    queue.enqueue(Burst{3});
    queue.flush();
    CHECK(seen == std::vector<i32>{1, 2, 3, 10});
    queue.flush();
    CHECK(seen == std::vector<i32>{1, 2, 3, 10});
}

TEST_CASE("events_scheduler: disconnect_all_in_direct_callback_is_stable") {
    EventBus bus;
    ConnectionGroup group;
    DirectGroupProbe probe;
    probe.group = &group;
    DirectPeerProbe peer;
    std::vector<i32> callable_seen;
    auto sub = bus.subscribe<CrossEvent>([&](const CrossEvent& ev) { callable_seen.push_back(ev.value); });

    bus.connect_scoped<CrossEvent, &DirectGroupProbe::on_event>(group, probe);
    bus.connect_scoped<CrossEvent, &DirectPeerProbe::on_event>(group, peer);
    bus.trigger<CrossEvent>(CrossEvent{1});
    CHECK(probe.seen == std::vector<i32>{1});
    CHECK(peer.seen.empty());
    CHECK(callable_seen == std::vector<i32>{1});

    bus.trigger<CrossEvent>(CrossEvent{2});
    CHECK(probe.seen == std::vector<i32>{1});
    CHECK(peer.seen.empty());
    CHECK(callable_seen == std::vector<i32>{1, 2});

    DirectSelfReleaseProbe self_probe;
    auto self_conn = bus.connect<CrossEvent, &DirectSelfReleaseProbe::on_event>(self_probe);
    self_probe.connection = &self_conn;
    bus.trigger<CrossEvent>(CrossEvent{3});
    bus.trigger<CrossEvent>(CrossEvent{4});
    CHECK(self_probe.seen == std::vector<i32>{3});
    CHECK(callable_seen == std::vector<i32>{1, 2, 3, 4});
    (void)sub;
}

} // namespace
