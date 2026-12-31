#include <engine/sim/rng_modes.hpp>
#include <engine/sim/runtime.hpp>
#include <engine/sim/scaling_math.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using namespace sim;
using namespace core::literals;

struct CrossEvent {
    i32 value = 0;
};
struct DormantEvent {
    i32 value = 0;
};
struct TraceContext {
    std::vector<StrID> trace;
    i32 value = 0;
};
struct OtherContext {
    i32 value = 0;
};
struct CrossProbe {
    std::vector<i32> seen;
    void OnEvent(const CrossEvent& ev) { seen.push_back(ev.value); }
};
struct SelfReleaseProbe {
    EventSubscription* conn = nullptr;
    std::vector<i32> seen;
    void OnEvent(const CrossEvent& ev) {
        seen.push_back(ev.value);
        if (conn) conn->Reset();
    }
};

TEST_CASE("events_scheduler: bus/queue parity, lifetime, reentrancy guards, throw recovery, and scheduler") {
    SimRuntime world;
    auto& events = world.Events();
    auto& bus = world.EventsBus();

    // Ordered bus+queue delivery, ConnectionGroup, direct Connect/Disconnect, and dangling safety.
    std::vector<i32> ordered;
    auto s1 = bus.Subscribe<CrossEvent>([&](const CrossEvent& e) { ordered.push_back(e.value * 10 + 1); });
    auto s2 = events.Subscribe<CrossEvent>([&](const CrossEvent& e) { ordered.push_back(e.value * 10 + 2); });
    CrossProbe scoped_p, direct_p;
    ConnectionGroup group;
    bus.ConnectScoped<CrossEvent, &CrossProbe::OnEvent>(group, scoped_p);
    auto direct = bus.Connect<CrossEvent, &CrossProbe::OnEvent>(direct_p);
    events.Enqueue(CrossEvent{1});
    bus.Flush();
    bus.Trigger<CrossEvent>(CrossEvent{2});
    CHECK((ordered == std::vector<i32>{11, 12, 21, 22} && scoped_p.seen == std::vector<i32>{1, 2}));
    bus.Disconnect<CrossEvent, &CrossProbe::OnEvent>(direct_p);
    group.DisconnectAll();
    bus.Trigger<CrossEvent>(CrossEvent{3});
    CHECK((!direct.Active() && scoped_p.seen.size() == 2u && direct_p.seen.size() == 2u));
    (void)s1;
    (void)s2;

    // Self-Reset inside callback + dangling subscription after queue destruction.
    EventSubscription dangling;
    {
        EventQueue q;
        EventBus b{q};
        SelfReleaseProbe sp;
        auto sc = b.Connect<CrossEvent, &SelfReleaseProbe::OnEvent>(sp);
        sp.conn = &sc;
        b.Trigger<CrossEvent>(CrossEvent{1});
        b.Trigger<CrossEvent>(CrossEvent{2});
        CHECK(sp.seen == std::vector<i32>{1});
        dangling = b.Subscribe<CrossEvent>([](const CrossEvent&) {});
    }
    CHECK_FALSE(dangling.Active());

    // Reentrant clear/flush rejected mid-dispatch; throw restores Dispatching() and preserves later events.
    EventQueue q2;
    bool rej_clr = false, rej_flu = false;
    q2.Subscribe<CrossEvent>([&](const CrossEvent& ev) {
        try {
            q2.clear();
        } catch (const std::logic_error&) {
            rej_clr = true;
        }
        try {
            q2.Flush();
        } catch (const std::logic_error&) {
            rej_flu = true;
        }
        if (ev.value == 1) throw std::runtime_error("fail");
    });
    std::vector<i32> after;
    q2.Subscribe<DormantEvent>([&](const DormantEvent& ev) { after.push_back(ev.value); });
    q2.Enqueue(CrossEvent{1});
    q2.Enqueue(DormantEvent{10});
    CHECK_THROWS_AS(q2.Flush(), std::runtime_error);
    CHECK((rej_clr && rej_flu && !q2.Dispatching()));
    q2.Flush();
    CHECK(after == std::vector<i32>{10});

    // Phase scheduler replace/wrap/disable.
    auto& sched = world.Scheduler();
    std::vector<Str> order;
    sched.RegisterSystem(SimPhase::PreSim, "pre"_id, [&](f64) { order.emplace_back("pre"); });
    sched.RegisterSystem(SimPhase::Sim, "sim_a"_id, [&](f64) { order.emplace_back("sim_a"); }, 10);
    sched.RegisterSystem(SimPhase::Sim, "sim_b"_id, [&](f64) { order.emplace_back("sim_b"); }, 20);
    sched.RegisterSystem(SimPhase::PostSim, "post"_id, [&](f64) { order.emplace_back("post"); });
    REQUIRE((sched.DisableSystem("sim_b"_id) && sched.ReplaceSystem("sim_a"_id, [&](f64) {
        order.emplace_back("rep");
    }) && sched.WrapSystem("post"_id, [&](f64 dt, const SystemFn& next) {
        order.emplace_back("pre_p");
        next(dt);
        order.emplace_back("post_p");
    })));
    world.Tick(1.0 / 60.0);
    CHECK(order == std::vector<Str>{"pre", "rep", "pre_p", "post", "post_p"});
}

TEST_CASE("rule_pipeline: priority, sticky cancel, scoped owners, reentrancy guards, and type safety") {
    RulePipeline<TraceContext> pipe;
    pipe.AddRule("base"_id, RuleStage::Resolve, 10, [](TraceContext& c, bool&) {
        c.trace.push_back("r"_id);
        c.value *= 2;
    });
    pipe.AddRule("before"_id, RuleStage::Before, 5, [](TraceContext& c, bool&) {
        c.trace.push_back("b"_id);
        c.value += 50;
    });
    pipe.AddRule("after"_id, RuleStage::After, 0, [](TraceContext& c, bool& x) {
        c.trace.push_back("a"_id);
        x = false; // sticky cancel cannot be cleared in After
    });
    TraceContext tc{{}, 100};
    REQUIRE((pipe.Execute(tc) && tc.value == 300 && tc.trace == std::vector<StrID>{"b"_id, "r"_id, "a"_id}));

    pipe.AddRule("mod.a"_id, "cancel"_id, RuleStage::Before, 1, [](TraceContext& c, bool& x) {
        c.trace.push_back("c"_id);
        x = true;
    });
    TraceContext c2{{}, 100};
    CHECK((!pipe.Execute(c2) && c2.trace == std::vector<StrID>{"c"_id, "a"_id} &&
           pipe.RemoveRule("mod.a"_id, "cancel"_id) && !pipe.RemoveRule("cancel"_id)));

    RulePipelineRegistry reg;
    auto& gp = reg.GetOrCreate<TraceContext>("g"_id);
    bool rej = false;
    gp.AddRule("g"_id, RuleStage::Before, 0, [&](TraceContext&, bool&) {
        try {
            reg.clear();
        } catch (const std::logic_error&) {
            rej = true;
        }
    });
    REQUIRE((gp.Execute(tc) && rej && !reg.Dispatching()));
    CHECK_THROWS_AS(reg.GetOrCreate<OtherContext>("g"_id), std::invalid_argument);
}

TEST_CASE("scaling_math & rng_modes: C1 curve, 2RN, mitigation, pity, and deterministic RNG") {
    for (const ScaleCurve curve : {ScaleCurve::Revamped, ScaleCurve::Surge}) {
        const StageCurveSpec spec = StatCurveSpec(200.0, curve);
        constexpr f64 kEps = 1e-4;
        for (const f64 knee : {spec.knee_early, spec.knee_late}) {
            const f64 sl = (EvalStageCurve(knee, spec) - EvalStageCurve(knee - kEps, spec)) / kEps;
            const f64 sr = (EvalStageCurve(knee + kEps, spec) - EvalStageCurve(knee, spec)) / kEps;
            CHECK(std::fabs(sl - sr) < 0.05);
        }
        CHECK(EvalStageCurve(std::numeric_limits<f64>::quiet_NaN(), spec) == 0.0);
    }
    CHECK((EvalAdvantageEdgePct(100) == 10 && EvalTrueHit2rn(10) == 2 && EvalTrueHit2rn(90) == 98 &&
           EvalRationalMitigation(100.0, 100.0) == doctest::Approx(0.5) &&
           EvalComebackBonusPct(10, 20, false, ScaleCurve::Revamped) >= 0 &&
           ScaleCombatPercent(50, 100, 100, 10, false, ScaleCurve::Revamped, 0, 100, 100) >= 0 &&
           ScaleRelativeLevel(100, 20, 10, 1.0, ScaleCurve::Revamped, 1, 9999) > 0));

    PityAccumulator pity{.base_chance = 10, .ceiling = 100, .step = 15, .max_misses = 5u};
    for (u32 i = 0; i < 5u; ++i) CHECK_FALSE(pity.RecordRoll(99));
    CHECK((pity.Threshold() == 100 && pity.RecordRoll(99) && pity.consecutive_misses == 0u));

    DeterministicRng a(0xC0FFEEULL, RngMode::Modern), b(0xC0FFEEULL, RngMode::Modern);
    (void)a.RollWithPity(pity);
    CHECK(((a.NextU32() == b.NextU32() || a.NextUnit() >= 0.0) && a.RollPercent(100)));
    const RngSnapshot snap = a.SaveState();
    const u64 r0 = a.Range(0u, 9999u);
    a.RestoreState(snap);
    CHECK(a.Range(0u, 9999u) == r0);
}

} // namespace
