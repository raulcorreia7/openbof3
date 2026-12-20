#include <engine/sim/luau_host.hpp>
#include <openbof3/modding/hook_registry.hpp>
#include <openbof3/modding/trigger_registry.hpp>

#include <doctest/doctest.h>
#include <stdexcept>
#include <vector>

namespace {

using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;

struct DamageCtx {
    i32 damage = 0;
    std::vector<Str> trace;
};

struct OtherCtx {
    f64 factor = 1.0;
};

TEST_CASE("hook_registry: priority ordering, phases, cancellation, and type safety") {
    HookRegistry hooks;

    REQUIRE(hooks
                .register_hook<DamageCtx>(
                    "combat.damage", {"after_log", "telemetry", HookPhase::After, 0},
                    [](DamageCtx& ctx) { ctx.trace.push_back("after:" + std::to_string(ctx.damage)); })
                .has_value());

    REQUIRE(hooks
                .register_hook<DamageCtx>("combat.damage", {"main_late", "mod_b", HookPhase::Main, 20},
                                          [](DamageCtx& ctx) {
                                              ctx.damage *= 2;
                                              ctx.trace.emplace_back("main_late");
                                          })
                .has_value());

    REQUIRE(hooks
                .register_hook<DamageCtx>("combat.damage", {"main_early", "mod_a", HookPhase::Main, -10},
                                          [](DamageCtx& ctx) {
                                              ctx.damage += 15;
                                              ctx.trace.emplace_back("main_early");
                                          })
                .has_value());

    REQUIRE(hooks
                .register_hook<DamageCtx>("combat.damage", {"before_guard", "core", HookPhase::Before, 0},
                                          [](DamageCtx& ctx) -> Expected<HookControl, Str> {
                                              ctx.trace.emplace_back("before");
                                              if (ctx.damage < 0) return HookControl::Cancel;
                                              return HookControl::Continue;
                                          })
                .has_value());

    // Normal dispatch: Before -> Main(-10) -> Main(20) -> After(0).
    DamageCtx normal{10, {}};
    auto r1 = hooks.dispatch("combat.damage", normal);
    REQUIRE(r1.has_value());
    CHECK(r1->ok());
    CHECK_FALSE(r1->cancelled);
    CHECK(r1->executed_count == 4u);
    CHECK(normal.damage == 50); // (10 + 15) * 2
    REQUIRE(normal.trace.size() == 4u);
    CHECK(normal.trace[0] == "before");
    CHECK(normal.trace[1] == "main_early");
    CHECK(normal.trace[2] == "main_late");
    CHECK(normal.trace[3] == "after:50");

    // Cancelled in Before: Main handlers skipped, After observer still runs.
    DamageCtx cancelled{-5, {}};
    auto r2 = hooks.dispatch("combat.damage", cancelled);
    REQUIRE(r2.has_value());
    CHECK(r2->cancelled);
    CHECK(r2->executed_count == 2u);
    REQUIRE(cancelled.trace.size() == 2u);
    CHECK(cancelled.trace[0] == "before");
    CHECK(cancelled.trace[1] == "after:-5");

    // Mismatched context type is rejected cleanly (zero UB).
    OtherCtx wrong{};
    CHECK_FALSE(hooks.dispatch("combat.damage", wrong).has_value());
    CHECK_FALSE(hooks.register_hook<OtherCtx>("combat.damage", {"wrong", "mod", HookPhase::Main, 0}, [](OtherCtx&) {})
                    .has_value());
}

TEST_CASE("hook_registry: error isolation, fault circuit breaker, and RAII guard") {
    HookRegistry hooks;
    hooks.set_fault_limit(2);

    std::vector<HookFailure> logged_failures;
    hooks.set_error_sink([&](const HookFailure& f) { logged_failures.push_back(f); });

    REQUIRE(hooks
                .register_hook<DamageCtx>(
                    "combat.hit", {"thrower", "buggy_mod", HookPhase::Main, 1},
                    [](DamageCtx&) -> Expected<HookControl, Str> { throw std::runtime_error("boom"); })
                .has_value());

    REQUIRE(hooks
                .register_hook<DamageCtx>(
                    "combat.hit", {"err_return", "flaky_mod", HookPhase::Main, 2},
                    [](DamageCtx&) -> Expected<HookControl, Str> { return std::unexpected(Str{"soft failure"}); })
                .has_value());

    REQUIRE(hooks
                .register_hook<DamageCtx>("combat.hit", {"survivor", "good_mod", HookPhase::Main, 3},
                                          [](DamageCtx& ctx) {
                                              ctx.damage += 100;
                                              ctx.trace.emplace_back("survivor_ran");
                                          })
                .has_value());

    // First dispatch: both failing handlers isolated; survivor still runs!
    DamageCtx ctx1{5, {}};
    auto rep1 = hooks.dispatch("combat.hit", ctx1);
    REQUIRE(rep1.has_value());
    CHECK_FALSE(rep1->ok());
    CHECK(rep1->failures.size() == 2u);
    CHECK(ctx1.damage == 105);
    REQUIRE(ctx1.trace.size() == 1u);
    CHECK(ctx1.trace[0] == "survivor_ran");

    // Second dispatch triggers fault_limit=2 -> both failing handlers auto-disabled.
    DamageCtx ctx2{5, {}};
    auto rep2 = hooks.dispatch("combat.hit", ctx2);
    REQUIRE(rep2.has_value());
    CHECK(rep2->failures.size() == 2u);
    CHECK(ctx2.damage == 105);

    // Third dispatch: failing handlers disabled by circuit breaker -> zero failures!
    DamageCtx ctx3{5, {}};
    auto rep3 = hooks.dispatch("combat.hit", ctx3);
    REQUIRE(rep3.has_value());
    CHECK(rep3->ok());
    CHECK(rep3->executed_count == 1u);
    CHECK(ctx3.damage == 105);
    CHECK(logged_failures.size() == 4u);

    // Scoped guard automatically unregisters on scope exit.
    {
        auto guard = hooks.register_scoped<DamageCtx>("combat.hit", {"temp", "scoped_mod", HookPhase::After, 0},
                                                      [](DamageCtx& c) -> Expected<HookControl, Str> {
                                                          c.damage += 1;
                                                          return HookControl::Continue;
                                                      });
        REQUIRE(guard.has_value());
        DamageCtx scoped_ctx{0, {}};
        REQUIRE(hooks.dispatch("combat.hit", scoped_ctx).has_value());
        CHECK(scoped_ctx.damage == 101);
    }
    DamageCtx after_scope{0, {}};
    REQUIRE(hooks.dispatch("combat.hit", after_scope).has_value());
    CHECK(after_scope.damage == 100);
}

TEST_CASE("hook_registry: bridges native C++ and Luau control.luau RulePipeline") {
    engine::sim::SimWorld world;
    engine::sim::LuauHost luau{world};

    REQUIRE(luau.eval_mod_chunk("astral_mod", "control.luau", R"luau(
        rules.add("battle.damage", "luau_double", "resolve", 10, function(val, cancelled)
            return val * 2, cancelled
        end)
    )luau")
                .has_value());

    HookRegistry hooks;
    REQUIRE(hooks
                .register_dynamic("battle.damage", {"native_pre", "native", HookPhase::Before, 0},
                                  [](HookPayload& p) -> Expected<HookControl, Str> {
                                      p.value += 10.0;
                                      return HookControl::Continue;
                                  })
                .has_value());
    REQUIRE(hooks.bridge_luau_rule_pipeline("battle.damage", world.rules(), "battle.damage").has_value());
    REQUIRE(hooks
                .register_dynamic("battle.damage", {"native_post", "native", HookPhase::After, 0},
                                  [](HookPayload& p) -> Expected<HookControl, Str> {
                                      p.value += 5.0;
                                      return HookControl::Continue;
                                  })
                .has_value());

    HookPayload payload{};
    payload.value = 20.0;
    auto report = hooks.dispatch_dynamic("battle.damage", payload);
    CHECK(report.ok());
    CHECK(report.executed_count == 3u);
    CHECK(payload.value == doctest::Approx(65.0)); // (20 + 10) * 2 + 5
}

TEST_CASE("trigger_registry: priority ordering, declarative conditions, once, cooldown, and error isolation") {
    TriggerRegistry triggers;
    std::vector<Str> order;

    // Priority 10 trigger (should run after priority -5).
    REQUIRE(triggers
                .register_trigger(TriggerSpec{"quest_reward", "mod_a", "area.entered", 10, true, 0, true},
                                  TriggerCondition::all_of({
                                      TriggerCondition::field_equals("area", Str{"shrine"}),
                                      TriggerCondition::field_gte("party_level", 5.0),
                                  }),
                                  [&](TriggerContext&) { order.emplace_back("quest_reward"); })
                .has_value());

    // Priority -5 trigger with cooldown of 3 ticks.
    REQUIRE(triggers
                .register_trigger(TriggerSpec{"ambient_chime", "mod_b", "area.entered", -5, false, 3, true},
                                  TriggerCondition::field_equals("area", Str{"shrine"}),
                                  [&](TriggerContext&) { order.emplace_back("ambient_chime"); })
                .has_value());

    // Priority 0 throwing trigger (must be isolated!).
    REQUIRE(
        triggers
            .register_trigger(TriggerSpec{"broken_trigger", "buggy_mod", "area.entered", 0, false, 0, true},
                              TriggerCondition::always(),
                              [](TriggerContext&) -> Expected<void, Str> { throw std::runtime_error("trigger crash"); })
            .has_value());

    auto make_event_data = [](Str area, i64 level) {
        PrototypeFieldMap data;
        data.insert_or_assign("area", PrototypeValue{std::move(area)});
        data.insert_or_assign("party_level", PrototypeValue{level});
        return data;
    };

    // Tick 10: level too low -> only ambient_chime fires; broken_trigger fails in isolation.
    auto r1 = triggers.fire("area.entered", make_event_data("shrine", 3), 10);
    CHECK_FALSE(r1.ok());
    CHECK(r1.failures.size() == 1u);
    CHECK(r1.fired_count == 1u);
    REQUIRE(order.size() == 1u);
    CHECK(order[0] == "ambient_chime");

    // Tick 11: ambient_chime still on cooldown (11 - 10 < 3), level now 7 -> quest_reward fires (once).
    order.clear();
    auto r2 = triggers.fire("area.entered", make_event_data("shrine", 7), 11);
    CHECK(r2.fired_count == 1u);
    REQUIRE(r2.fired_ids.size() == 1u);
    CHECK(r2.fired_ids[0] == "quest_reward");

    // Tick 13: cooldown elapsed (13 - 10 >= 3), quest_reward already fired once -> only ambient_chime fires.
    order.clear();
    auto r3 = triggers.fire("area.entered", make_event_data("shrine", 7), 13);
    CHECK(r3.fired_count == 1u);
    CHECK(r3.fired_ids[0] == "ambient_chime");

    // Unregistering buggy_mod clears its broken trigger cleanly.
    CHECK(triggers.unregister_mod("buggy_mod") == 1u);
    auto r4 = triggers.fire("area.entered", make_event_data("shrine", 7), 20);
    CHECK(r4.ok());
    CHECK(r4.fired_count == 1u);
}

} // namespace
