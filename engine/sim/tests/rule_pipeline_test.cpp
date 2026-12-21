#include <engine/sim/events.hpp>

#include <algorithm>
#include <doctest/doctest.h>
#include <stdexcept>
#include <vector>

namespace {

using namespace engine::sim;
using namespace engine::core::literals;

struct TraceContext {
    std::vector<StrId> trace;
    i32 value = 0;
};

struct OtherContext {
    i32 value = 0;
};

TEST_CASE("rule_pipeline: scoped registration, replacement, and removal") {
    RulePipeline<TraceContext> pipe;
    const StrId mod_a{"mod.a"};
    const StrId mod_b{"mod.b"};
    const StrId shared{"shared"};

    pipe.add_rule(shared, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.trace.push_back("native"_id); });
    pipe.add_rule(mod_a, shared, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.trace.push_back("a"_id); });
    pipe.add_rule(mod_b, shared, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.trace.push_back("b"_id); });
    REQUIRE_MESSAGE(pipe.size() == 3u, "scoped rules with the same id must coexist across owners");

    TraceContext ctx{};
    REQUIRE(pipe.execute(ctx));
    REQUIRE(ctx.trace.size() == 3u);
    CHECK(ctx.trace[0] == "native"_id);
    CHECK(ctx.trace[1] == (mod_a < mod_b ? "a"_id : "b"_id));
    CHECK(ctx.trace[2] == (mod_a < mod_b ? "b"_id : "a"_id));

    pipe.add_rule(mod_a, shared, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.trace.push_back("a2"_id); });
    CHECK(pipe.size() == 3u);
    ctx.trace.clear();
    REQUIRE(pipe.execute(ctx));
    REQUIRE(ctx.trace.size() == 3u);
    CHECK_FALSE(std::ranges::contains(ctx.trace, "a"_id));
    CHECK(std::ranges::contains(ctx.trace, "a2"_id));

    CHECK(pipe.remove_rule(mod_a, shared));
    CHECK_FALSE(pipe.remove_rule(mod_a, shared));
    CHECK(pipe.size() == 2u);
    CHECK(pipe.remove_rule(shared));
    CHECK(pipe.size() == 1u);
    ctx.trace.clear();
    REQUIRE(pipe.execute(ctx));
    REQUIRE(ctx.trace.size() == 1u);
    CHECK(ctx.trace[0] == "b"_id);
}

TEST_CASE("rule_pipeline: deterministic stage, priority, owner, and id order") {
    RulePipeline<TraceContext> pipe;
    const StrId owner{"mod.owner"};
    const bool alpha_first = "alpha"_id < "beta"_id;

    pipe.add_rule(owner, "after"_id, RuleStage::After, 0,
                  [](TraceContext& ctx, bool&) { ctx.trace.push_back("after"_id); });
    pipe.add_rule(owner, "resolve"_id, RuleStage::Resolve, 0,
                  [](TraceContext& ctx, bool&) { ctx.trace.push_back("resolve"_id); });
    pipe.add_rule("native_before"_id, RuleStage::Before, 5,
                  [](TraceContext& ctx, bool&) { ctx.trace.push_back("native_before"_id); });
    pipe.add_rule(owner, "owner_before"_id, RuleStage::Before, 5,
                  [](TraceContext& ctx, bool&) { ctx.trace.push_back("owner_before"_id); });
    pipe.add_rule("late_before"_id, RuleStage::Before, 10,
                  [](TraceContext& ctx, bool&) { ctx.trace.push_back("late_before"_id); });
    pipe.add_rule("alpha"_id, RuleStage::Before, 5, [](TraceContext& ctx, bool&) { ctx.trace.push_back("alpha"_id); });
    pipe.add_rule("beta"_id, RuleStage::Before, 5, [](TraceContext& ctx, bool&) { ctx.trace.push_back("beta"_id); });

    TraceContext ctx{};
    REQUIRE(pipe.execute(ctx));
    const std::vector<StrId> expected{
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
        std::vector<StrId> trace;
        bool first_after_saw_cancel = false;
        bool second_after_saw_cancel = false;
    };

    RulePipeline<CancelContext> pipe;
    pipe.add_rule("cancel"_id, RuleStage::Before, 0, [](CancelContext& ctx, bool& cancelled) {
        ctx.trace.push_back("before"_id);
        cancelled = true;
    });
    pipe.add_rule("resolve"_id, RuleStage::Resolve, 0,
                  [](CancelContext& ctx, bool&) { ctx.trace.push_back("resolve"_id); });
    pipe.add_rule("after_first"_id, RuleStage::After, 0, [](CancelContext& ctx, bool& cancelled) {
        ctx.first_after_saw_cancel = cancelled;
        ctx.trace.push_back("after_first"_id);
        cancelled = false;
    });
    pipe.add_rule("after_second"_id, RuleStage::After, 1, [](CancelContext& ctx, bool& cancelled) {
        ctx.second_after_saw_cancel = cancelled;
        ctx.trace.push_back("after_second"_id);
    });

    CancelContext ctx{};
    REQUIRE_FALSE(pipe.execute(ctx));
    const std::vector<StrId> expected{"before"_id, "after_first"_id, "after_second"_id};
    CHECK(ctx.trace == expected);
    CHECK(ctx.first_after_saw_cancel);
    CHECK(ctx.second_after_saw_cancel);
}

TEST_CASE("rule_pipeline: reentrant mutation is rejected mid-dispatch") {
    RulePipeline<TraceContext> pipe;
    bool add_rejected = false;
    bool remove_rejected = false;
    pipe.add_rule("guard"_id, RuleStage::Before, 0, [&](TraceContext& ctx, bool&) {
        ctx.trace.push_back("guard"_id);
        try {
            pipe.add_rule("nested"_id, RuleStage::Resolve, 0, [](TraceContext&, bool&) {});
        } catch (const std::logic_error&) {
            add_rejected = true;
        }
        try {
            (void)pipe.remove_rule("guard"_id);
        } catch (const std::logic_error&) {
            remove_rejected = true;
        }
    });

    TraceContext ctx{};
    REQUIRE(pipe.execute(ctx));
    CHECK(add_rejected);
    CHECK(remove_rejected);
    CHECK(pipe.size() == 1u);
    const std::vector<StrId> expected{"guard"_id};
    CHECK(ctx.trace == expected);

    pipe.add_rule("nested"_id, RuleStage::After, 0, [](TraceContext&, bool&) {});
    CHECK(pipe.size() == 2u);
    CHECK(pipe.remove_rule("nested"_id));

    RulePipeline<TraceContext> throwing;
    throwing.add_rule("boom"_id, RuleStage::Resolve, 0, [](TraceContext&, bool&) { throw std::runtime_error("boom"); });
    CHECK_THROWS_AS(throwing.execute(ctx), std::runtime_error);
    CHECK_NOTHROW(throwing.add_rule("after_throw"_id, RuleStage::After, 0, [](TraceContext&, bool&) {}));
    CHECK(throwing.size() == 2u);
}

TEST_CASE("rule_pipeline: invalid registrations are rejected without replacing rules") {
    RulePipeline<TraceContext> pipe;
    const auto noop = [](TraceContext&, bool&) {};

    CHECK_THROWS_AS(pipe.add_rule(StrId{}, RuleStage::Resolve, 0, noop), std::invalid_argument);
    CHECK_THROWS_AS(pipe.add_rule("bad"_id, RuleStage::Resolve, 0, RulePipeline<TraceContext>::RuleFn{}),
                    std::invalid_argument);
    CHECK_THROWS_AS(pipe.add_rule("bad"_id, static_cast<RuleStage>(99), 0, noop), std::invalid_argument);
    CHECK(pipe.size() == 0u);

    pipe.add_rule("keep"_id, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.value = 7; });
    CHECK_THROWS_AS(pipe.add_rule("keep"_id, RuleStage::Resolve, 0, RulePipeline<TraceContext>::RuleFn{}),
                    std::invalid_argument);
    CHECK(pipe.size() == 1u);

    TraceContext ctx{};
    REQUIRE(pipe.execute(ctx));
    CHECK(ctx.value == 7);
}

TEST_CASE("rule_pipeline_registry: wrong-type access is safe") {
    RulePipelineRegistry registry;
    auto& pipeline = registry.get_or_create<TraceContext>("shared_pipe"_id);
    pipeline.add_rule("native"_id, RuleStage::Resolve, 0, [](TraceContext& ctx, bool&) { ctx.value = 3; });

    CHECK(&registry.get_or_create<TraceContext>("shared_pipe"_id) == &pipeline);
    CHECK_THROWS_AS(registry.get_or_create<OtherContext>("shared_pipe"_id), std::invalid_argument);

    RulePipeline<OtherContext>* mismatched = nullptr;
    CHECK_NOTHROW(mismatched = registry.try_get_or_create<OtherContext>("shared_pipe"_id));
    CHECK(mismatched == nullptr);
    CHECK(registry.try_get_or_create<TraceContext>("shared_pipe"_id) == &pipeline);
    CHECK(pipeline.size() == 1u);

    auto* other = registry.try_get_or_create<OtherContext>("other_pipe"_id);
    REQUIRE(other != nullptr);
    CHECK(registry.try_get_or_create<TraceContext>("other_pipe"_id) == nullptr);
    CHECK_THROWS_AS(registry.get_or_create<TraceContext>("other_pipe"_id), std::invalid_argument);

    CHECK(registry.try_get_or_create<TraceContext>(StrId{}) == nullptr);
    CHECK_THROWS_AS(registry.get_or_create<TraceContext>(StrId{}), std::invalid_argument);

    registry.clear();
    auto* fresh = registry.try_get_or_create<TraceContext>("shared_pipe"_id);
    REQUIRE(fresh != nullptr);
    CHECK(fresh->size() == 0u);
}

TEST_CASE("rule_pipeline_registry: clear is rejected while dispatching") {
    RulePipelineRegistry registry;
    CHECK_FALSE(registry.dispatching());

    auto& pipe = registry.get_or_create<TraceContext>("guarded_pipe"_id);
    bool saw_dispatching = false;
    bool clear_rejected = false;
    pipe.add_rule("probe"_id, RuleStage::Before, 0, [&](TraceContext& ctx, bool&) {
        saw_dispatching = registry.dispatching();
        try {
            registry.clear();
        } catch (const std::logic_error&) {
            clear_rejected = true;
        }
        ctx.trace.push_back("probe"_id);
    });

    TraceContext ctx{};
    REQUIRE(pipe.execute(ctx));
    CHECK(saw_dispatching);
    CHECK(clear_rejected);
    CHECK_FALSE(registry.dispatching());
    CHECK(pipe.size() == 1u);
    CHECK(&registry.get_or_create<TraceContext>("guarded_pipe"_id) == &pipe);
    CHECK(ctx.trace == std::vector<StrId>{"probe"_id});

    REQUIRE_NOTHROW(registry.clear());
    CHECK_FALSE(registry.dispatching());
    auto* fresh = registry.try_get_or_create<TraceContext>("guarded_pipe"_id);
    REQUIRE(fresh != nullptr);
    CHECK(fresh->size() == 0u);
}

TEST_CASE("rule_pipeline_registry: exception in rule restores dispatching state") {
    RulePipelineRegistry registry;
    auto& pipe = registry.get_or_create<TraceContext>("throwing_pipe"_id);
    bool saw_dispatching = false;
    pipe.add_rule("boom"_id, RuleStage::Resolve, 0, [&](TraceContext&, bool&) {
        saw_dispatching = registry.dispatching();
        throw std::runtime_error("boom");
    });

    TraceContext ctx{};
    CHECK_THROWS_AS(pipe.execute(ctx), std::runtime_error);
    CHECK(saw_dispatching);
    CHECK_FALSE(registry.dispatching());
    CHECK_NOTHROW(registry.clear());
    CHECK_FALSE(registry.dispatching());
}

TEST_CASE("event_queue: clear, flush, and reserve are rejected while dispatching") {
    struct Ping {
        i32 value = 0;
    };

    EventQueue queue;
    CHECK_FALSE(queue.dispatching());

    std::vector<i32> seen;
    bool saw_dispatching = false;
    bool clear_rejected = false;
    bool reserve_rejected = false;
    bool flush_rejected = false;
    const EventQueue::SubscriptionId id = queue.subscribe<Ping>([&](const Ping& ev) {
        if (ev.value != 1) {
            seen.push_back(ev.value);
            return;
        }
        saw_dispatching = queue.dispatching();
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
            queue.flush();
        } catch (const std::logic_error&) {
            flush_rejected = true;
        }
        seen.push_back(ev.value);
        queue.enqueue(Ping{2});
    });
    REQUIRE(id != EventQueue::kInvalidSubscription);

    queue.enqueue(Ping{1});
    REQUIRE_NOTHROW(queue.flush());
    CHECK(saw_dispatching);
    CHECK(clear_rejected);
    CHECK(reserve_rejected);
    CHECK(flush_rejected);
    CHECK_FALSE(queue.dispatching());
    CHECK(seen == std::vector<i32>{1});

    REQUIRE_NOTHROW(queue.flush());
    CHECK(seen == std::vector<i32>{1, 2});
    CHECK_FALSE(queue.dispatching());

    CHECK_NOTHROW(queue.reserve<Ping>(64));
    queue.enqueue(Ping{3});
    CHECK_NOTHROW(queue.clear());
    REQUIRE_NOTHROW(queue.flush());
    CHECK(seen == std::vector<i32>{1, 2});
    CHECK(queue.unsubscribe(id));
    CHECK(queue.subscription_count() == 0u);
}

TEST_CASE("event_queue: subscribe and unsubscribe remain safe during dispatch") {
    struct Ping {
        i32 value = 0;
    };

    EventQueue queue;
    std::vector<i32> seen;
    EventQueue::SubscriptionId first = EventQueue::kInvalidSubscription;
    EventQueue::SubscriptionId added = EventQueue::kInvalidSubscription;
    first = queue.subscribe<Ping>([&](const Ping& ev) {
        seen.push_back(ev.value);
        CHECK(queue.unsubscribe(first));
        added = queue.subscribe<Ping>([&](const Ping& inner) { seen.push_back(inner.value + 100); });
    });
    REQUIRE(first != EventQueue::kInvalidSubscription);

    queue.enqueue(Ping{1});
    queue.flush();
    CHECK(seen == std::vector<i32>{1});
    CHECK(queue.subscription_count() == 1u);
    CHECK_FALSE(queue.unsubscribe(first));

    REQUIRE(added != EventQueue::kInvalidSubscription);
    queue.enqueue(Ping{2});
    queue.flush();
    CHECK(seen == std::vector<i32>{1, 102});
    CHECK(queue.unsubscribe(added));
}

TEST_CASE("event_queue: exception in handler restores dispatch state") {
    struct Ping {
        i32 value = 0;
    };

    EventQueue queue;
    std::vector<i32> seen;
    bool saw_dispatching = false;
    const EventQueue::SubscriptionId boom = queue.subscribe<Ping>([&](const Ping&) {
        saw_dispatching = queue.dispatching();
        throw std::runtime_error("boom");
    });
    REQUIRE(boom != EventQueue::kInvalidSubscription);

    queue.enqueue(Ping{1});
    CHECK_THROWS_AS(queue.flush(), std::runtime_error);
    CHECK(saw_dispatching);
    CHECK_FALSE(queue.dispatching());
    CHECK(queue.unsubscribe(boom));

    const EventQueue::SubscriptionId steady = queue.subscribe<Ping>([&](const Ping& ev) { seen.push_back(ev.value); });
    REQUIRE(steady != EventQueue::kInvalidSubscription);
    queue.enqueue(Ping{2});
    REQUIRE_NOTHROW(queue.flush());
    CHECK(seen == std::vector<i32>{2});
    CHECK_FALSE(queue.dispatching());
    CHECK_NOTHROW(queue.clear());
    CHECK_NOTHROW(queue.reserve<Ping>(16));
    CHECK_NOTHROW(queue.flush());
    CHECK(queue.unsubscribe(steady));
}

} // namespace
