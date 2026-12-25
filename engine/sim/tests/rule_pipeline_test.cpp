#include <engine/sim/events.hpp>

#include <algorithm>
#include <doctest/doctest.h>
#include <stdexcept>
#include <vector>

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
