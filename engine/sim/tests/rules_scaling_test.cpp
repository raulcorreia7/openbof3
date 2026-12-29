#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>
#include <engine/sim/rule_pipeline.hpp>
#include <engine/sim/scaling_math.hpp>

#include <algorithm>
#include <cmath>
#include <doctest/doctest.h>
#include <stdexcept>
#include <vector>

namespace scaling_math_test_section {

namespace {

using namespace sim;

TEST_CASE("scaling_math: 3-stage curve is C1-continuous and monotonic") {
    for (const ScaleCurve curve : {ScaleCurve::Revamped, ScaleCurve::Surge}) {
        const StageCurveSpec spec = StatCurveSpec(200.0, curve);
        constexpr f64 kEps = 1e-4;

        for (const f64 knee : {spec.knee_early, spec.knee_late}) {
            const f64 left = EvalStageCurve(knee - kEps, spec);
            const f64 at = EvalStageCurve(knee, spec);
            const f64 right = EvalStageCurve(knee + kEps, spec);
            const f64 slope_l = (at - left) / kEps;
            const f64 slope_r = (right - at) / kEps;
            CHECK(std::fabs(slope_l - slope_r) < 0.05);
        }

        f64 prev = -1.0;
        for (i32 x = 0; x <= 600; x += 20) {
            const f64 cur = EvalStageCurve(static_cast<f64>(x), spec);
            CHECK(cur >= prev);
            prev = cur;
        }
        CHECK(EvalStageCurve(-5.0, spec) == 0.0);
        CHECK(EvalStageCurve(std::numeric_limits<f64>::quiet_NaN(), spec) == 0.0);
    }
}

TEST_CASE("scaling_math: advantage edge, comeback bonus, and relative level") {
    CHECK(EvalAdvantageEdgePct(0) == 0);
    CHECK(EvalAdvantageEdgePct(100) == 10);
    CHECK(EvalAdvantageEdgePct(-100) == 10);
    CHECK(EvalAdvantageEdgePct(500) == 10);

    CHECK(ApplyAdvantageEdge(100, false, 100) == 100);
    CHECK(ApplyAdvantageEdge(100, true, 100) == 110);

    CHECK(EvalComebackBonusPct(50, 100, true, ScaleCurve::Revamped) == 0);
    CHECK(EvalComebackBonusPct(10, 100, false, ScaleCurve::Revamped) == 0);
    CHECK(EvalComebackBonusPct(10, 100, true, ScaleCurve::Classic) == 0);
    const i32 low_rev = EvalComebackBonusPct(1, 100, true, ScaleCurve::Revamped);
    const i32 low_surge = EvalComebackBonusPct(1, 100, true, ScaleCurve::Surge);
    CHECK(low_rev > 0);
    CHECK(low_surge > low_rev);

    const i64 up_scale = ScaleRelativeLevel(100, 60, 30, 1.0, ScaleCurve::Revamped, 1, 10000);
    const i64 down_scale = ScaleRelativeLevel(100, 15, 30, 1.0, ScaleCurve::Revamped, 1, 10000);
    CHECK(up_scale > 100);
    CHECK(down_scale < 100);
    CHECK(ScaleCombatPercent(120, 200, 20, 50, true, ScaleCurve::Revamped) > 100);
}

TEST_CASE("scaling_math: 2RN true hit and rational mitigation") {
    CHECK(EvalTrueHit2rn(0) == 0);
    CHECK(EvalTrueHit2rn(10) == 2);
    CHECK(EvalTrueHit2rn(50) == 50);
    CHECK(EvalTrueHit2rn(90) == 98);
    CHECK(EvalTrueHit2rn(100) == 100);
    CHECK(EvalTrueHit2rn(-20) == 0);
    CHECK(EvalTrueHit2rn(140) == 100);

    CHECK(EvalRationalMitigation(0.0, 100.0) == 0.0);
    CHECK(EvalRationalMitigation(100.0, 100.0) == doctest::Approx(0.5));
    CHECK(EvalRationalMitigation(300.0, 100.0) == doctest::Approx(0.75));
    CHECK(EvalRationalMitigation(10000.0, 100.0) < 1.0);
}

TEST_CASE("scaling_math: PRD/BLP pity accumulator guarantees hit and resets") {
    PityAccumulator pity{.base_chance = 10, .ceiling = 100, .step = 15, .max_misses = 5u};
    CHECK(pity.Threshold() == 10);
    CHECK_FALSE(pity.RecordRoll(90));
    CHECK(pity.consecutive_misses == 1u);
    CHECK(pity.Threshold() == 25);

    for (u32 i = 0; i < 4u; ++i) {
        CHECK_FALSE(pity.RecordRoll(99));
    }
    CHECK(pity.Threshold() == 100);
    CHECK(pity.RecordRoll(99));
    CHECK(pity.consecutive_misses == 0u);
    CHECK(pity.Threshold() == 10);
}

TEST_CASE("rng_modes: determinism, snapshot restore, and mode curves") {
    constexpr u64 kSeed = 0xC0FFEE123456789BULL;
    for (const RngMode mode : {RngMode::Original, RngMode::Modern, RngMode::Lucky, RngMode::RawModern}) {
        DeterministicRng a(kSeed, mode);
        DeterministicRng b(kSeed, mode);
        for (u32 i = 0; i < 16u; ++i) {
            CHECK(a.NextU32() == b.NextU32());
        }
        const RngSnapshot snap = a.SaveState();
        const u64 expected = a.Range(0u, 9999u);
        const f64 expected_u = a.NextUnit();
        a.RestoreState(snap);
        CHECK(a.Range(0u, 9999u) == expected);
        CHECK(a.NextUnit() == expected_u);
    }

    constexpr u32 kTrials = 4000u;
    DeterministicRng raw(42u, RngMode::RawModern);
    DeterministicRng modern(42u, RngMode::Modern);
    DeterministicRng lucky(42u, RngMode::Lucky);
    u32 raw_hits = 0u;
    u32 mod_hits = 0u;
    u32 lucky_hits = 0u;
    for (u32 i = 0; i < kTrials; ++i) {
        if (raw.RollPercent(85, true)) ++raw_hits;
        if (modern.RollPercent(85, true)) ++mod_hits;
        if (lucky.RollPercent(85, true)) ++lucky_hits;
    }
    CHECK(mod_hits > raw_hits);
    CHECK(lucky_hits >= mod_hits);
}

TEST_CASE("rng_modes: roll_with_pity eventually succeeds deterministically") {
    DeterministicRng rng(99u, RngMode::Modern);
    PityAccumulator pity{.base_chance = 1, .ceiling = 100, .step = 25, .max_misses = 4u};
    bool hit = false;
    for (u32 i = 0; i < 5u; ++i) {
        if (rng.RollWithPity(pity, false)) {
            hit = true;
            break;
        }
    }
    CHECK(hit);
    CHECK(pity.consecutive_misses == 0u);
}

} // namespace

} // namespace scaling_math_test_section

namespace rule_pipeline_test_section {

namespace {

using namespace sim;
using namespace core::literals;

struct TraceContext {
    std::vector<StrID> trace;
    i32 value = 0;
};

struct OtherContext {
    i32 value = 0;
};

TEST_CASE("rule_pipeline: scoped registration, replacement, and removal") {
    RulePipeline<TraceContext> pipe;
    const StrID mod_a{"mod.a"};
    const StrID mod_b{"mod.b"};
    const StrID shared{"shared"};

    pipe.AddRule(shared, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.trace.push_back("native"_id); });
    pipe.AddRule(mod_a, shared, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.trace.push_back("a"_id); });
    pipe.AddRule(mod_b, shared, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.trace.push_back("b"_id); });
    REQUIRE_MESSAGE(pipe.size() == 3u, "scoped rules with the same id must coexist across owners");

    TraceContext ctx{};
    REQUIRE(pipe.Execute(ctx));
    REQUIRE(ctx.trace.size() == 3u);
    CHECK(ctx.trace[0] == "native"_id);
    CHECK(ctx.trace[1] == (mod_a < mod_b ? "a"_id : "b"_id));
    CHECK(ctx.trace[2] == (mod_a < mod_b ? "b"_id : "a"_id));

    pipe.AddRule(mod_a, shared, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.trace.push_back("a2"_id); });
    CHECK(pipe.size() == 3u);
    ctx.trace.clear();
    REQUIRE(pipe.Execute(ctx));
    REQUIRE(ctx.trace.size() == 3u);
    CHECK_FALSE(std::ranges::contains(ctx.trace, "a"_id));
    CHECK(std::ranges::contains(ctx.trace, "a2"_id));

    CHECK(pipe.RemoveRule(mod_a, shared));
    CHECK_FALSE(pipe.RemoveRule(mod_a, shared));
    CHECK(pipe.size() == 2u);
    CHECK(pipe.RemoveRule(shared));
    CHECK(pipe.size() == 1u);
    ctx.trace.clear();
    REQUIRE(pipe.Execute(ctx));
    REQUIRE(ctx.trace.size() == 1u);
    CHECK(ctx.trace[0] == "b"_id);
}

TEST_CASE("rule_pipeline: deterministic stage, priority, owner, and id order") {
    RulePipeline<TraceContext> pipe;
    const StrID owner{"mod.owner"};
    const bool alpha_first = "alpha"_id < "beta"_id;

    pipe.AddRule(owner, "after"_id, RuleStage::After, 0,
                 [](TraceContext& ctx, bool&) { ctx.trace.push_back("after"_id); });
    pipe.AddRule(owner, "resolve"_id, RuleStage::Resolve, 0,
                 [](TraceContext& ctx, bool&) { ctx.trace.push_back("resolve"_id); });
    pipe.AddRule("native_before"_id, RuleStage::Before, 5,
                 [](TraceContext& ctx, bool&) { ctx.trace.push_back("native_before"_id); });
    pipe.AddRule(owner, "owner_before"_id, RuleStage::Before, 5,
                 [](TraceContext& ctx, bool&) { ctx.trace.push_back("owner_before"_id); });
    pipe.AddRule("late_before"_id, RuleStage::Before, 10,
                 [](TraceContext& ctx, bool&) { ctx.trace.push_back("late_before"_id); });
    pipe.AddRule("alpha"_id, RuleStage::Before, 5, [](TraceContext& ctx, bool&) { ctx.trace.push_back("alpha"_id); });
    pipe.AddRule("beta"_id, RuleStage::Before, 5, [](TraceContext& ctx, bool&) { ctx.trace.push_back("beta"_id); });

    TraceContext ctx{};
    REQUIRE(pipe.Execute(ctx));
    const std::vector<StrID> expected{
        alpha_first ? "alpha"_id : "beta"_id,
        alpha_first ? "beta"_id : "alpha"_id,
        "native_before"_id,
        "owner_before"_id,
        "late_before"_id,
        "resolve"_id,
        "after"_id,
    };
    CHECK(ctx.trace == expected);
}

TEST_CASE("rule_pipeline: cancellation is sticky through After") {
    struct CancelContext {
        std::vector<StrID> trace;
        bool first_after_saw_cancel = false;
        bool second_after_saw_cancel = false;
    };

    RulePipeline<CancelContext> pipe;
    pipe.AddRule("cancel"_id, RuleStage::Before, 0, [](CancelContext& ctx, bool& cancelled) {
        ctx.trace.push_back("before"_id);
        cancelled = true;
    });
    pipe.AddRule("resolve"_id, RuleStage::Resolve, 0,
                 [](CancelContext& ctx, bool&) { ctx.trace.push_back("resolve"_id); });
    pipe.AddRule("after_first"_id, RuleStage::After, 0, [](CancelContext& ctx, bool& cancelled) {
        ctx.first_after_saw_cancel = cancelled;
        ctx.trace.push_back("after_first"_id);
        cancelled = false;
    });
    pipe.AddRule("after_second"_id, RuleStage::After, 1, [](CancelContext& ctx, bool& cancelled) {
        ctx.second_after_saw_cancel = cancelled;
        ctx.trace.push_back("after_second"_id);
    });

    CancelContext ctx{};
    REQUIRE_FALSE(pipe.Execute(ctx));
    const std::vector<StrID> expected{"before"_id, "after_first"_id, "after_second"_id};
    CHECK(ctx.trace == expected);
    CHECK(ctx.first_after_saw_cancel);
    CHECK(ctx.second_after_saw_cancel);
}

TEST_CASE("rule_pipeline: reentrant mutation is rejected mid-dispatch") {
    RulePipeline<TraceContext> pipe;
    bool add_rejected = false;
    bool remove_rejected = false;
    pipe.AddRule("guard"_id, RuleStage::Before, 0, [&](TraceContext& ctx, bool&) {
        ctx.trace.push_back("guard"_id);
        try {
            pipe.AddRule("nested"_id, RuleStage::Resolve, 0, [](TraceContext&, bool&) {});
        } catch (const std::logic_error&) {
            add_rejected = true;
        }
        try {
            (void)pipe.RemoveRule("guard"_id);
        } catch (const std::logic_error&) {
            remove_rejected = true;
        }
    });

    TraceContext ctx{};
    REQUIRE(pipe.Execute(ctx));
    CHECK(add_rejected);
    CHECK(remove_rejected);
    CHECK(pipe.size() == 1u);
    const std::vector<StrID> expected{"guard"_id};
    CHECK(ctx.trace == expected);

    pipe.AddRule("nested"_id, RuleStage::After, 0, [](TraceContext&, bool&) {});
    CHECK(pipe.size() == 2u);
    CHECK(pipe.RemoveRule("nested"_id));

    RulePipeline<TraceContext> throwing;
    throwing.AddRule("boom"_id, RuleStage::Resolve, 0, [](TraceContext&, bool&) { throw std::runtime_error("boom"); });
    CHECK_THROWS_AS(throwing.Execute(ctx), std::runtime_error);
    CHECK_NOTHROW(throwing.AddRule("after_throw"_id, RuleStage::After, 0, [](TraceContext&, bool&) {}));
    CHECK(throwing.size() == 2u);
}

TEST_CASE("rule_pipeline: invalid registrations are rejected without replacing rules") {
    RulePipeline<TraceContext> pipe;
    const auto noop = [](TraceContext&, bool&) {};

    CHECK_THROWS_AS(pipe.AddRule(StrID{}, RuleStage::Resolve, 0, noop), std::invalid_argument);
    CHECK_THROWS_AS(pipe.AddRule("bad"_id, RuleStage::Resolve, 0, RulePipeline<TraceContext>::RuleFn{}),
                    std::invalid_argument);
    CHECK_THROWS_AS(pipe.AddRule("bad"_id, static_cast<RuleStage>(99), 0, noop), std::invalid_argument);
    CHECK(pipe.size() == 0u);

    pipe.AddRule("keep"_id, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.value = 7; });
    CHECK_THROWS_AS(pipe.AddRule("keep"_id, RuleStage::Resolve, 0, RulePipeline<TraceContext>::RuleFn{}),
                    std::invalid_argument);
    CHECK(pipe.size() == 1u);

    TraceContext ctx{};
    REQUIRE(pipe.Execute(ctx));
    CHECK(ctx.value == 7);
}

TEST_CASE("rule_pipeline_registry: wrong-type access is safe") {
    RulePipelineRegistry registry;
    auto& pipeline = registry.GetOrCreate<TraceContext>("shared_pipe"_id);
    pipeline.AddRule("native"_id, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.value = 3; });

    CHECK(&registry.GetOrCreate<TraceContext>("shared_pipe"_id) == &pipeline);
    CHECK_THROWS_AS(registry.GetOrCreate<OtherContext>("shared_pipe"_id), std::invalid_argument);

    RulePipeline<OtherContext>* mismatched = nullptr;
    CHECK_NOTHROW(mismatched = registry.TryGetOrCreate<OtherContext>("shared_pipe"_id));
    CHECK(mismatched == nullptr);
    CHECK(registry.TryGetOrCreate<TraceContext>("shared_pipe"_id) == &pipeline);
    CHECK(pipeline.size() == 1u);

    auto* other = registry.TryGetOrCreate<OtherContext>("other_pipe"_id);
    REQUIRE(other != nullptr);
    CHECK(registry.TryGetOrCreate<TraceContext>("other_pipe"_id) == nullptr);
    CHECK_THROWS_AS(registry.GetOrCreate<TraceContext>("other_pipe"_id), std::invalid_argument);

    CHECK(registry.TryGetOrCreate<TraceContext>(StrID{}) == nullptr);
    CHECK_THROWS_AS(registry.GetOrCreate<TraceContext>(StrID{}), std::invalid_argument);

    registry.clear();
    auto* fresh = registry.TryGetOrCreate<TraceContext>("shared_pipe"_id);
    REQUIRE(fresh != nullptr);
    CHECK(fresh->size() == 0u);
}

TEST_CASE("rule_pipeline_registry: clear is rejected while dispatching") {
    RulePipelineRegistry registry;
    CHECK_FALSE(registry.Dispatching());

    auto& pipe = registry.GetOrCreate<TraceContext>("guarded_pipe"_id);
    bool saw_dispatching = false;
    bool clear_rejected = false;
    pipe.AddRule("probe"_id, RuleStage::Before, 0, [&](TraceContext& ctx, bool&) {
        saw_dispatching = registry.Dispatching();
        try {
            registry.clear();
        } catch (const std::logic_error&) {
            clear_rejected = true;
        }
        ctx.trace.push_back("probe"_id);
    });

    TraceContext ctx{};
    REQUIRE(pipe.Execute(ctx));
    CHECK(saw_dispatching);
    CHECK(clear_rejected);
    CHECK_FALSE(registry.Dispatching());
    CHECK(pipe.size() == 1u);
    CHECK(&registry.GetOrCreate<TraceContext>("guarded_pipe"_id) == &pipe);
    CHECK(ctx.trace == std::vector<StrID>{"probe"_id});

    REQUIRE_NOTHROW(registry.clear());
    CHECK_FALSE(registry.Dispatching());
    auto* fresh = registry.TryGetOrCreate<TraceContext>("guarded_pipe"_id);
    REQUIRE(fresh != nullptr);
    CHECK(fresh->size() == 0u);
}

TEST_CASE("rule_pipeline_registry: exception in rule restores dispatching state") {
    RulePipelineRegistry registry;
    auto& pipe = registry.GetOrCreate<TraceContext>("throwing_pipe"_id);
    bool saw_dispatching = false;
    pipe.AddRule("boom"_id, RuleStage::Resolve, 0, [&](TraceContext&, bool&) {
        saw_dispatching = registry.Dispatching();
        throw std::runtime_error("boom");
    });

    TraceContext ctx{};
    CHECK_THROWS_AS(pipe.Execute(ctx), std::runtime_error);
    CHECK(saw_dispatching);
    CHECK_FALSE(registry.Dispatching());
    CHECK_NOTHROW(registry.clear());
    CHECK_FALSE(registry.Dispatching());
}

TEST_CASE("event_queue: clear, flush, and reserve are rejected while dispatching") {
    struct Ping {
        i32 value = 0;
    };

    EventQueue queue;
    CHECK_FALSE(queue.Dispatching());

    std::vector<i32> seen;
    bool saw_dispatching = false;
    bool clear_rejected = false;
    bool reserve_rejected = false;
    bool flush_rejected = false;
    const EventQueue::SubscriptionID id = queue.Subscribe<Ping>([&](const Ping& ev) {
        if (ev.value != 1) {
            seen.push_back(ev.value);
            return;
        }
        saw_dispatching = queue.Dispatching();
        try {
            queue.clear();
        } catch (const std::logic_error&) {
            clear_rejected = true;
        }
        try {
            queue.reserve<Ping>(4096);
        } catch (const std::logic_error&) {
            reserve_rejected = true;
        }
        try {
            queue.Flush();
        } catch (const std::logic_error&) {
            flush_rejected = true;
        }
        seen.push_back(ev.value);
        queue.Enqueue(Ping{2});
    });
    REQUIRE(id != EventQueue::kInvalidSubscription);

    queue.Enqueue(Ping{1});
    REQUIRE_NOTHROW(queue.Flush());
    CHECK(saw_dispatching);
    CHECK(clear_rejected);
    CHECK(reserve_rejected);
    CHECK(flush_rejected);
    CHECK_FALSE(queue.Dispatching());
    CHECK(seen == std::vector<i32>{1});

    REQUIRE_NOTHROW(queue.Flush());
    CHECK(seen == std::vector<i32>{1, 2});
    CHECK_FALSE(queue.Dispatching());

    CHECK_NOTHROW(queue.reserve<Ping>(64));
    queue.Enqueue(Ping{3});
    CHECK_NOTHROW(queue.clear());
    REQUIRE_NOTHROW(queue.Flush());
    CHECK(seen == std::vector<i32>{1, 2});
    CHECK(queue.Unsubscribe(id));
    CHECK(queue.SubscriptionCount() == 0u);
}

TEST_CASE("event_queue: subscribe and unsubscribe remain safe during dispatch") {
    struct Ping {
        i32 value = 0;
    };

    EventQueue queue;
    std::vector<i32> seen;
    EventQueue::SubscriptionID first = EventQueue::kInvalidSubscription;
    EventQueue::SubscriptionID added = EventQueue::kInvalidSubscription;
    first = queue.Subscribe<Ping>([&](const Ping& ev) {
        seen.push_back(ev.value);
        CHECK(queue.Unsubscribe(first));
        added = queue.Subscribe<Ping>([&](const Ping& inner) { seen.push_back(inner.value + 100); });
    });
    REQUIRE(first != EventQueue::kInvalidSubscription);

    queue.Enqueue(Ping{1});
    queue.Flush();
    CHECK(seen == std::vector<i32>{1});
    CHECK(queue.SubscriptionCount() == 1u);
    CHECK_FALSE(queue.Unsubscribe(first));

    REQUIRE(added != EventQueue::kInvalidSubscription);
    queue.Enqueue(Ping{2});
    queue.Flush();
    CHECK(seen == std::vector<i32>{1, 102});
    CHECK(queue.Unsubscribe(added));
}

TEST_CASE("event_queue: exception in handler restores dispatch state") {
    struct Ping {
        i32 value = 0;
    };

    EventQueue queue;
    std::vector<i32> seen;
    bool saw_dispatching = false;
    const EventQueue::SubscriptionID boom = queue.Subscribe<Ping>([&](const Ping&) {
        saw_dispatching = queue.Dispatching();
        throw std::runtime_error("boom");
    });
    REQUIRE(boom != EventQueue::kInvalidSubscription);

    queue.Enqueue(Ping{1});
    CHECK_THROWS_AS(queue.Flush(), std::runtime_error);
    CHECK(saw_dispatching);
    CHECK_FALSE(queue.Dispatching());
    CHECK(queue.Unsubscribe(boom));

    const EventQueue::SubscriptionID steady = queue.Subscribe<Ping>([&](const Ping& ev) { seen.push_back(ev.value); });
    REQUIRE(steady != EventQueue::kInvalidSubscription);
    queue.Enqueue(Ping{2});
    REQUIRE_NOTHROW(queue.Flush());
    CHECK(seen == std::vector<i32>{2});
    CHECK_FALSE(queue.Dispatching());
    CHECK_NOTHROW(queue.clear());
    CHECK_NOTHROW(queue.reserve<Ping>(16));
    CHECK_NOTHROW(queue.Flush());
    CHECK(queue.Unsubscribe(steady));
}

} // namespace

} // namespace rule_pipeline_test_section
