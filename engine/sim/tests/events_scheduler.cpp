#include <engine/core/jobs.hpp>
#include <engine/sim/world.hpp>

#include <atomic>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace engine::sim;
using namespace engine::core::literals;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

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

void test_deferred_events_and_no_reentrancy() {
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
    check(flush_calls == 0u, "deferred event fired before flush");

    events.flush();
    check(flush_calls == 1u, "re-entrant event fired in same flush instead of deferring");
    check(reg.view<Transform>().size() == 2u, "first flush entity spawn count mismatch");

    events.flush();
    check(flush_calls == 2u, "deferred re-entrant event did not fire on second flush");
    check(reg.view<Transform>().size() == 3u, "second flush entity spawn count mismatch");
}

void test_rule_pipeline_priority_and_cancel() {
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
    check(pipe.execute(ctx), "pipeline should not be cancelled");
    check(ctx.amount == 300, "pipeline amount mismatch");
    check(ctx.trace.size() == 3u && ctx.trace[0] == "before_5" && ctx.trace[1] == "resolve" && ctx.trace[2] == "after",
          "pipeline stage order mismatch");

    // Add a higher-priority Before rule that cancels Resolve
    pipe.add_rule("invincible_cancel"_id, RuleStage::Before, 1, [](DamageContext& ctx_in, bool& cancelled) {
        ctx_in.trace.emplace_back("cancel_1");
        ctx_in.amount = 0;
        cancelled = true;
    });

    DamageContext ctx2{};
    check(!pipe.execute(ctx2), "pipeline should report cancelled");
    check(ctx2.amount == 0, "cancelled pipeline still applied damage");
    check(ctx2.trace.size() == 2u && ctx2.trace[0] == "cancel_1" && ctx2.trace[1] == "after",
          "cancelled pipeline did not skip Before/Resolve and run After");
}

void test_connection_group_cleanup() {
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
    check(obs.constructs == 1u && obs.destroys == 1u, "ConnectionGroup observer did not fire");

    group.disconnect_all();
    const entt::entity e2 = reg.create();
    reg.emplace<Transform>(e2);
    reg.destroy(e2);
    check(obs.constructs == 1u && obs.destroys == 1u, "ConnectionGroup did not disconnect observers");
}

void test_phase_scheduler_and_organizer_waves() {
    SimWorld world;
    auto& sched = world.scheduler();
    std::vector<Str> order;

    sched.register_system(SimPhase::PreSim, "pre"_id, [&](entt::registry&, f64) { order.emplace_back("pre"); });
    sched.register_system(SimPhase::Sim, "sim_a"_id, [&](entt::registry&, f64) { order.emplace_back("sim_a"); }, 10);
    sched.register_system(SimPhase::Sim, "sim_b"_id, [&](entt::registry&, f64) { order.emplace_back("sim_b"); }, 20);
    sched.register_system(SimPhase::PostSim, "post"_id, [&](entt::registry&, f64) { order.emplace_back("post"); });

    // Replaceable System Registry: disable, replace, wrap
    check(sched.disable_system("sim_b"_id), "disable_system failed");
    check(sched.replace_system("sim_a"_id, [&](entt::registry&, f64) { order.emplace_back("sim_a_replaced"); }),
          "replace_system failed");
    check(sched.wrap_system("post"_id,
                            [&](entt::registry& r, f64 dt, const SystemFn& next) {
                                order.emplace_back("post_before");
                                next(r, dt);
                                order.emplace_back("post_after");
                            }),
          "wrap_system failed");

    world.tick(1.0 / 60.0);
    check(order.size() == 5u && order[0] == "pre" && order[1] == "sim_a_replaced" && order[2] == "post_before" &&
              order[3] == "post" && order[4] == "post_after",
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
    check(waves == 2u, "expected exactly 2 organizer dependency waves");

    auto view = reg.view<const CompC>();
    check(view.size() == kEntities, "CompC view size mismatch");
    for (const entt::entity e : view) {
        check(view.get<const CompC>(e).v == 33, "organizer parallel wave output mismatch (expected 11+22=33)");
    }
}

} // namespace

int main() {
    try {
        test_deferred_events_and_no_reentrancy();
        test_rule_pipeline_priority_and_cancel();
        test_connection_group_cleanup();
        test_phase_scheduler_and_organizer_waves();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
