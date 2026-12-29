#include <engine/core/jobs/jobs.hpp>
#include <engine/sim/rng_modes.hpp>
#include <engine/sim/runtime.hpp>
#include <engine/sim/scaling_math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <stdexcept>
#include <vector>

namespace events_scheduler_test {

using core::i32;
using core::Str;
using core::StrID;
using core::u32;
using sim::ConnectionGroup;
using sim::EventSubscription;

struct SpawnRequestEvent {
    u32 count = 0;
};
struct DamageContext {
    i32 amount = 100;
    std::vector<Str> trace;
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
struct NewTriggerEvent {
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
struct DirectGroupProbe {
    ConnectionGroup* group = nullptr;
    std::vector<i32> seen;
    void OnEvent(const CrossEvent& ev) {
        seen.push_back(ev.value);
        if (group != nullptr) group->DisconnectAll();
    }
};
struct DirectSelfReleaseProbe {
    EventSubscription* connection = nullptr;
    std::vector<i32> seen;
    void OnEvent(const CrossEvent& ev) {
        seen.push_back(ev.value);
        if (connection != nullptr) connection->Reset();
    }
};

} // namespace events_scheduler_test

namespace {

using namespace sim;
using namespace core::literals;
using namespace events_scheduler_test;

TEST_CASE("events_scheduler: deferred events, bus/queue parity, lifetime, and disconnect stability") {
    SimRuntime world;
    auto& events = world.Events();
    auto& bus = world.EventsBus();

    // Deferred enqueue & no same-flush reentrancy.
    u32 flush_calls = 0u;
    u32 spawned = 0u;
    events.Subscribe<SpawnRequestEvent>([&](const SpawnRequestEvent& ev) {
        ++flush_calls;
        spawned += ev.count;
        if (ev.count == 2u) events.Enqueue(SpawnRequestEvent{1u});
    });
    events.Enqueue(SpawnRequestEvent{2u});
    CHECK(flush_calls == 0u);
    events.Flush();
    CHECK((flush_calls == 1u && spawned == 2u));
    events.Flush();
    CHECK((flush_calls == 2u && spawned == 3u));

    // Bus + queue share ordered queue; ConnectionGroup + direct Connect/Disconnect.
    std::vector<i32> ordered;
    auto s1 = bus.Subscribe<CrossEvent>([&](const CrossEvent& e) { ordered.push_back(e.value * 10 + 1); });
    auto s2 = events.Subscribe<CrossEvent>([&](const CrossEvent& e) { ordered.push_back(e.value * 10 + 2); });
    CrossProbe scoped_p;
    CrossProbe direct_p;
    ConnectionGroup group;
    bus.ConnectScoped<CrossEvent, &CrossProbe::OnEvent>(group, scoped_p);
    auto direct = bus.Connect<CrossEvent, &CrossProbe::OnEvent>(direct_p);
    CHECK(direct.Active());

    events.Enqueue(CrossEvent{1});
    bus.Flush();
    bus.Emit<CrossEvent>(CrossEvent{2});
    events.Flush();
    bus.Trigger<CrossEvent>(CrossEvent{3});
    CHECK((ordered == std::vector<i32>{11, 12, 21, 22, 31, 32} && scoped_p.seen == std::vector<i32>{1, 2, 3} &&
           direct_p.seen == std::vector<i32>{1, 2, 3}));

    bus.Disconnect<CrossEvent, &CrossProbe::OnEvent>(direct_p);
    CHECK_FALSE(direct.Active());
    ordered.clear();
    bus.Trigger<CrossEvent>(CrossEvent{4});
    CHECK((ordered == std::vector<i32>{41, 42} && direct_p.seen == std::vector<i32>{1, 2, 3}));
    group.DisconnectAll();
    CHECK(group.empty());
    bus.Trigger<CrossEvent>(CrossEvent{5});
    CHECK(scoped_p.seen == std::vector<i32>{1, 2, 3, 4});
    (void)s1;
    (void)s2;

    // Dormant event type enqueued during dispatch defers to next barrier.
    SimRuntime w2;
    std::vector<i32> first_seen;
    std::vector<i32> dormant_seen;
    auto fs = w2.EventsBus().Subscribe<CrossEvent>([&](const CrossEvent& ev) {
        first_seen.push_back(ev.value);
        if (ev.value == 1) {
            w2.EventsBus().Emit<DormantEvent>(DormantEvent{7});
            w2.Events().Enqueue(CrossEvent{2});
        }
    });
    w2.Events().Enqueue(CrossEvent{1});
    w2.Events().Flush();
    CHECK(first_seen == std::vector<i32>{1});
    auto ds = w2.EventsBus().Subscribe<DormantEvent>([&](const DormantEvent& ev) { dormant_seen.push_back(ev.value); });
    w2.Events().Flush();
    CHECK((first_seen == std::vector<i32>{1, 2} && dormant_seen == std::vector<i32>{7}));
    (void)fs;
    (void)ds;

    // Subscription lifetime tracks queue across bus/queue destruction.
    EventQueue q;
    EventSubscription sub;
    EventSubscription dsub;
    CrossProbe p;
    i32 fired = 0;
    {
        EventBus tmp_bus{q};
        sub = tmp_bus.Subscribe<CrossEvent>([&](const CrossEvent&) { ++fired; });
        dsub = tmp_bus.Connect<CrossEvent, &CrossProbe::OnEvent>(p);
        CHECK(q.SubscriptionCount() == 2u);
    }
    q.Trigger<CrossEvent>(CrossEvent{1});
    CHECK((fired == 1 && p.seen == std::vector<i32>{1}));
    sub.Reset();
    q.Trigger<CrossEvent>(CrossEvent{2});
    CHECK((fired == 1 && p.seen == std::vector<i32>{1, 2}));
    dsub.Reset();
    CHECK(q.SubscriptionCount() == 0u);

    EventSubscription dangling;
    CrossProbe dp;
    {
        EventQueue temp;
        EventBus tb{temp};
        dangling = tb.Connect<CrossEvent, &CrossProbe::OnEvent>(dp);
        CHECK((dangling.Active() && temp.SubscriptionCount() == 1u));
    }
    CHECK_FALSE(dangling.Active());
    dangling.Reset();

    // DisconnectAll / self-Reset inside direct callback is stable.
    EventBus db;
    ConnectionGroup dg;
    DirectGroupProbe gp{&dg, {}};
    CrossProbe peer;
    std::vector<i32> cseen;
    auto csub = db.Subscribe<CrossEvent>([&](const CrossEvent& e) { cseen.push_back(e.value); });
    db.ConnectScoped<CrossEvent, &DirectGroupProbe::OnEvent>(dg, gp);
    db.ConnectScoped<CrossEvent, &CrossProbe::OnEvent>(dg, peer);
    db.Trigger<CrossEvent>(CrossEvent{1});
    db.Trigger<CrossEvent>(CrossEvent{2});
    CHECK((gp.seen == std::vector<i32>{1} && peer.seen.empty() && cseen == std::vector<i32>{1, 2}));
    DirectSelfReleaseProbe sp;
    auto sc = db.Connect<CrossEvent, &DirectSelfReleaseProbe::OnEvent>(sp);
    sp.connection = &sc;
    db.Trigger<CrossEvent>(CrossEvent{3});
    db.Trigger<CrossEvent>(CrossEvent{4});
    CHECK((sp.seen == std::vector<i32>{3} && cseen == std::vector<i32>{1, 2, 3, 4}));
    (void)csub;
}

TEST_CASE("events_scheduler: queue dispatch guards, dynamic subscribe/unsubscribe, and throw recovery") {
    EventQueue q;
    std::vector<i32> seen;
    EventQueue::SubscriptionID added = EventQueue::kInvalidSubscription;
    q.Subscribe<RawCallbackEvent>([&](const RawCallbackEvent&) {
        added = q.Subscribe<NewTriggerEvent>([&](const NewTriggerEvent& e) { seen.push_back(e.value); });
        q.Trigger<NewTriggerEvent>(NewTriggerEvent{5});
    });
    q.Enqueue(RawCallbackEvent{1});
    q.Flush();
    q.Trigger<NewTriggerEvent>(NewTriggerEvent{7});
    CHECK((seen == std::vector<i32>{5, 7} && q.Unsubscribe(added)));

    // Reentrant clear/reserve/flush rejected mid-dispatch; self-unsubscribe + subscribe safe.
    EventQueue q2;
    seen.clear();
    bool saw_disp = false;
    bool rej_clr = false;
    bool rej_res = false;
    bool rej_flu = false;
    EventQueue::SubscriptionID first = EventQueue::kInvalidSubscription;
    EventQueue::SubscriptionID second = EventQueue::kInvalidSubscription;
    first = q2.Subscribe<CrossEvent>([&](const CrossEvent& ev) {
        saw_disp = q2.Dispatching();
        try {
            q2.clear();
        } catch (const std::logic_error&) {
            rej_clr = true;
        }
        try {
            q2.reserve<CrossEvent>(4096);
        } catch (const std::logic_error&) {
            rej_res = true;
        }
        try {
            q2.Flush();
        } catch (const std::logic_error&) {
            rej_flu = true;
        }
        seen.push_back(ev.value);
        CHECK(q2.Unsubscribe(first));
        second = q2.Subscribe<CrossEvent>([&](const CrossEvent& in) { seen.push_back(in.value + 100); });
        q2.Enqueue(CrossEvent{2});
    });
    q2.Enqueue(CrossEvent{1});
    REQUIRE_NOTHROW(q2.Flush());
    CHECK((saw_disp && rej_clr && rej_res && rej_flu && !q2.Dispatching() && seen == std::vector<i32>{1}));
    REQUIRE_NOTHROW(q2.Flush());
    CHECK((seen == std::vector<i32>{1, 102} && q2.Unsubscribe(second)));
    CHECK_NOTHROW(q2.reserve<CrossEvent>(64));
    q2.Enqueue(CrossEvent{3});
    q2.clear();
    q2.Flush();
    CHECK(seen == std::vector<i32>{1, 102});

    // Handler throw restores Dispatching() and preserves later undispatched events.
    EventQueue q3;
    seen.clear();
    q3.Subscribe<CrossEvent>([&](const CrossEvent& ev) {
        seen.push_back(ev.value);
        if (ev.value == 1) throw std::runtime_error("fail");
    });
    q3.Subscribe<DormantEvent>([&](const DormantEvent& ev) { seen.push_back(ev.value); });
    q3.Enqueue(CrossEvent{1});
    q3.Enqueue(CrossEvent{2});
    q3.Enqueue(DormantEvent{10});
    CHECK_THROWS_AS(q3.Flush(), std::runtime_error);
    CHECK((!q3.Dispatching() && seen == std::vector<i32>{1}));
    q3.Enqueue(CrossEvent{3});
    q3.Flush();
    CHECK(seen == std::vector<i32>{1, 2, 3, 10});
}

TEST_CASE("events_scheduler: phase scheduler replace/wrap/disable") {
    SimRuntime world;
    auto& sched = world.Scheduler();
    std::vector<Str> order;
    sched.RegisterSystem(SimPhase::PreSim, "pre"_id, [&](f64) { order.emplace_back("pre"); });
    sched.RegisterSystem(SimPhase::Sim, "sim_a"_id, [&](f64) { order.emplace_back("sim_a"); }, 10);
    sched.RegisterSystem(SimPhase::Sim, "sim_b"_id, [&](f64) { order.emplace_back("sim_b"); }, 20);
    sched.RegisterSystem(SimPhase::PostSim, "post"_id, [&](f64) { order.emplace_back("post"); });

    REQUIRE(sched.DisableSystem("sim_b"_id));
    REQUIRE(sched.ReplaceSystem("sim_a"_id, [&](f64) { order.emplace_back("sim_a_replaced"); }));
    REQUIRE(sched.WrapSystem("post"_id, [&](f64 dt, const SystemFn& next) {
        order.emplace_back("post_before");
        next(dt);
        order.emplace_back("post_after");
    }));
    world.Tick(1.0 / 60.0);
    CHECK(order == std::vector<Str>{"pre", "sim_a_replaced", "post_before", "post", "post_after"});
}

TEST_CASE("rule_pipeline: priority, sticky cancel, scoped owners, guards, and registry safety") {
    // Priority & cancel via SimRuntime::Rules().
    SimRuntime world;
    auto& dp = world.Rules().GetOrCreate<DamageContext>("damage_calc"_id);
    dp.AddRule("base"_id, RuleStage::Resolve, 10, [](DamageContext& c, bool&) {
        c.trace.emplace_back("r");
        c.amount *= 2;
    });
    dp.AddRule("after"_id, RuleStage::After, 0, [](DamageContext& c, bool&) { c.trace.emplace_back("a"); });
    dp.AddRule("before"_id, RuleStage::Before, 5, [](DamageContext& c, bool&) {
        c.trace.emplace_back("b");
        c.amount += 50;
    });
    DamageContext d1{};
    REQUIRE((dp.Execute(d1) && d1.amount == 300 && d1.trace == std::vector<Str>{"b", "r", "a"}));
    dp.AddRule("cancel"_id, RuleStage::Before, 1, [](DamageContext& c, bool& x) {
        c.trace.emplace_back("c");
        c.amount = 0;
        x = true;
    });
    DamageContext d2{};
    REQUIRE((!dp.Execute(d2) && d2.amount == 0 && d2.trace == std::vector<Str>{"c", "a"}));

    // Scoped owners, deterministic ordering, replacement, removal.
    RulePipeline<TraceContext> pipe;
    const StrID mod_a{"mod.a"};
    const StrID mod_b{"mod.b"};
    const StrID shared{"shared"};
    pipe.AddRule(shared, RuleStage::Resolve, 0, [](TraceContext& c, bool&) { c.trace.push_back("native"_id); });
    pipe.AddRule(mod_a, shared, RuleStage::Resolve, 0, [](TraceContext& c, bool&) { c.trace.push_back("a"_id); });
    pipe.AddRule(mod_b, shared, RuleStage::Resolve, 0, [](TraceContext& c, bool&) { c.trace.push_back("b"_id); });
    REQUIRE(pipe.size() == 3u);
    TraceContext tc{};
    REQUIRE(pipe.Execute(tc));
    CHECK((tc.trace[0] == "native"_id && tc.trace[1] == (mod_a < mod_b ? "a"_id : "b"_id)));
    pipe.AddRule(mod_a, shared, RuleStage::Resolve, 0, [](TraceContext& c, bool&) { c.trace.push_back("a2"_id); });
    CHECK((pipe.size() == 3u && pipe.RemoveRule(mod_a, shared) && !pipe.RemoveRule(mod_a, shared) &&
           pipe.RemoveRule(shared)));
    tc.trace.clear();
    REQUIRE((pipe.Execute(tc) && tc.trace == std::vector<StrID>{"b"_id}));

    // Sticky cancellation through After.
    struct CancelCtx {
        std::vector<StrID> trace;
        bool s1 = false, s2 = false;
    };
    RulePipeline<CancelCtx> cpipe;
    cpipe.AddRule("c"_id, RuleStage::Before, 0, [](CancelCtx& c, bool& x) {
        c.trace.push_back("b"_id);
        x = true;
    });
    cpipe.AddRule("r"_id, RuleStage::Resolve, 0, [](CancelCtx& c, bool&) { c.trace.push_back("r"_id); });
    cpipe.AddRule("a1"_id, RuleStage::After, 0, [](CancelCtx& c, bool& x) {
        c.s1 = x;
        c.trace.push_back("a1"_id);
        x = false;
    });
    cpipe.AddRule("a2"_id, RuleStage::After, 1, [](CancelCtx& c, bool& x) {
        c.s2 = x;
        c.trace.push_back("a2"_id);
    });
    CancelCtx cc{};
    CHECK((!cpipe.Execute(cc) && cc.s1 && cc.s2 && cc.trace == std::vector<StrID>{"b"_id, "a1"_id, "a2"_id}));

    // Invalid registrations & reentrant mutation guards + registry type-safety & clear guard.
    const auto noop = [](TraceContext&, bool&) {};
    CHECK_THROWS_AS(pipe.AddRule(StrID{}, RuleStage::Resolve, 0, noop), std::invalid_argument);
    CHECK_THROWS_AS(pipe.AddRule("bad"_id, RuleStage::Resolve, 0, RulePipeline<TraceContext>::RuleFn{}),
                    std::invalid_argument);
    CHECK_THROWS_AS(pipe.AddRule("bad"_id, static_cast<RuleStage>(99), 0, noop), std::invalid_argument);

    RulePipelineRegistry reg;
    auto& gp = reg.GetOrCreate<TraceContext>("guarded"_id);
    bool rej_add = false;
    bool rej_rem = false;
    bool rej_clr = false;
    bool saw_disp = false;
    gp.AddRule("g"_id, RuleStage::Before, 0, [&](TraceContext&, bool&) {
        saw_disp = reg.Dispatching();
        try {
            gp.AddRule("n"_id, RuleStage::Resolve, 0, noop);
        } catch (const std::logic_error&) {
            rej_add = true;
        }
        try {
            (void)gp.RemoveRule("g"_id);
        } catch (const std::logic_error&) {
            rej_rem = true;
        }
        try {
            reg.clear();
        } catch (const std::logic_error&) {
            rej_clr = true;
        }
    });
    REQUIRE(gp.Execute(tc));
    CHECK((saw_disp && rej_add && rej_rem && rej_clr && !reg.Dispatching()));
    CHECK_THROWS_AS(reg.GetOrCreate<OtherContext>("guarded"_id), std::invalid_argument);
    CHECK((reg.TryGetOrCreate<OtherContext>("guarded"_id) == nullptr &&
           reg.TryGetOrCreate<TraceContext>(StrID{}) == nullptr));

    auto& tp = reg.GetOrCreate<TraceContext>("throw"_id);
    tp.AddRule("boom"_id, RuleStage::Resolve, 0, [](TraceContext&, bool&) { throw std::runtime_error("boom"); });
    CHECK_THROWS_AS(tp.Execute(tc), std::runtime_error);
    CHECK_FALSE(reg.Dispatching());
    CHECK_NOTHROW(reg.clear());
}

TEST_CASE("scaling_math & rng_modes: C1 curve, advantage/comeback, 2RN, mitigation, pity, and deterministic RNG") {
    for (const ScaleCurve curve : {ScaleCurve::Revamped, ScaleCurve::Surge}) {
        const StageCurveSpec spec = StatCurveSpec(200.0, curve);
        constexpr f64 kEps = 1e-4;
        for (const f64 knee : {spec.knee_early, spec.knee_late}) {
            const f64 sl = (EvalStageCurve(knee, spec) - EvalStageCurve(knee - kEps, spec)) / kEps;
            const f64 sr = (EvalStageCurve(knee + kEps, spec) - EvalStageCurve(knee, spec)) / kEps;
            CHECK(std::fabs(sl - sr) < 0.05);
        }
        f64 prev = -1.0;
        for (i32 x = 0; x <= 600; x += 20) {
            const f64 cur = EvalStageCurve(static_cast<f64>(x), spec);
            CHECK(cur >= prev);
            prev = cur;
        }
        CHECK(
            (EvalStageCurve(-5.0, spec) == 0.0 && EvalStageCurve(std::numeric_limits<f64>::quiet_NaN(), spec) == 0.0));
    }

    CHECK((EvalAdvantageEdgePct(0) == 0 && EvalAdvantageEdgePct(100) == 10 && EvalAdvantageEdgePct(-100) == 10 &&
           EvalAdvantageEdgePct(500) == 10 && ApplyAdvantageEdge(100, false, 100) == 100 &&
           ApplyAdvantageEdge(100, true, 100) == 110));
    CHECK((EvalComebackBonusPct(50, 100, true, ScaleCurve::Revamped) == 0 &&
           EvalComebackBonusPct(10, 100, false, ScaleCurve::Revamped) == 0 &&
           EvalComebackBonusPct(10, 100, true, ScaleCurve::Classic) == 0));
    const i32 low_rev = EvalComebackBonusPct(1, 100, true, ScaleCurve::Revamped);
    CHECK((low_rev > 0 && EvalComebackBonusPct(1, 100, true, ScaleCurve::Surge) > low_rev));
    CHECK((ScaleRelativeLevel(100, 60, 30, 1.0, ScaleCurve::Revamped, 1, 10000) > 100 &&
           ScaleRelativeLevel(100, 15, 30, 1.0, ScaleCurve::Revamped, 1, 10000) < 100 &&
           ScaleCombatPercent(120, 200, 20, 50, true, ScaleCurve::Revamped) > 100));

    for (const auto& [in, exp] :
         std::array<std::pair<i32, i32>, 7>{{{-20, 0}, {0, 0}, {10, 2}, {50, 50}, {90, 98}, {100, 100}, {140, 100}}}) {
        CHECK(EvalTrueHit2rn(in) == exp);
    }
    CHECK((EvalRationalMitigation(0.0, 100.0) == 0.0 && EvalRationalMitigation(100.0, 100.0) == doctest::Approx(0.5) &&
           EvalRationalMitigation(300.0, 100.0) == doctest::Approx(0.75) &&
           EvalRationalMitigation(10000.0, 100.0) < 1.0));

    PityAccumulator pity{.base_chance = 10, .ceiling = 100, .step = 15, .max_misses = 5u};
    CHECK((pity.Threshold() == 10 && !pity.RecordRoll(90) && pity.Threshold() == 25));
    for (u32 i = 0; i < 4u; ++i) CHECK_FALSE(pity.RecordRoll(99));
    CHECK((pity.Threshold() == 100 && pity.RecordRoll(99) && pity.consecutive_misses == 0u && pity.Threshold() == 10));

    constexpr u64 kSeed = 0xC0FFEE123456789BULL;
    for (const RngMode mode : {RngMode::Original, RngMode::Modern, RngMode::Lucky, RngMode::RawModern}) {
        DeterministicRng a(kSeed, mode);
        DeterministicRng b(kSeed, mode);
        for (u32 i = 0; i < 16u; ++i) CHECK(a.NextU32() == b.NextU32());
        const RngSnapshot snap = a.SaveState();
        const u64 er = a.Range(0u, 9999u);
        const f64 eu = a.NextUnit();
        a.RestoreState(snap);
        CHECK((a.Range(0u, 9999u) == er && a.NextUnit() == eu));
    }
    DeterministicRng raw(42u, RngMode::RawModern);
    DeterministicRng mod(42u, RngMode::Modern);
    DeterministicRng lucky(42u, RngMode::Lucky);
    u32 rh = 0u;
    u32 mh = 0u;
    u32 lh = 0u;
    for (u32 i = 0; i < 4000u; ++i) {
        rh += raw.RollPercent(85, true) ? 1u : 0u;
        mh += mod.RollPercent(85, true) ? 1u : 0u;
        lh += lucky.RollPercent(85, true) ? 1u : 0u;
    }
    CHECK((mh > rh && lh >= mh));

    DeterministicRng prng(99u, RngMode::Modern);
    PityAccumulator p2{.base_chance = 1, .ceiling = 100, .step = 25, .max_misses = 4u};
    bool hit = false;
    for (u32 i = 0; i < 5u && !hit; ++i) hit = prng.RollWithPity(p2, false);
    CHECK((hit && p2.consecutive_misses == 0u));
}

} // namespace
