#include <engine/sim/luau_host.hpp>
#include <openbof3/modding/hook_registry.hpp>
#include <openbof3/modding/trigger_registry.hpp>

#include <doctest/doctest.h>
#include <stdexcept>
#include <string>
#include <utility>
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

TEST_CASE("hook_registry: cancellation consistency across phases") {
    HookRegistry hooks;
    std::vector<Str> trace;

    REQUIRE(hooks
                .register_hook<DamageCtx>("cancel.main", {"before", "mod_a", HookPhase::Before, 0},
                                          [&](DamageCtx&) { trace.emplace_back("before"); })
                .has_value());
    REQUIRE(hooks
                .register_hook<DamageCtx>("cancel.main", {"main_a", "mod_a", HookPhase::Main, 0},
                                          [&](DamageCtx&) -> Expected<HookControl, Str> {
                                              trace.emplace_back("main_a");
                                              return HookControl::Cancel;
                                          })
                .has_value());
    REQUIRE(hooks
                .register_hook<DamageCtx>("cancel.main", {"main_b", "mod_a", HookPhase::Main, 1},
                                          [&](DamageCtx&) { trace.emplace_back("main_b"); })
                .has_value());
    REQUIRE(hooks
                .register_hook<DamageCtx>("cancel.main", {"after", "mod_a", HookPhase::After, 0},
                                          [&](DamageCtx&) { trace.emplace_back("after"); })
                .has_value());

    DamageCtx ctx{};
    auto report = hooks.dispatch("cancel.main", ctx);
    REQUIRE(report.has_value());
    CHECK(report->cancelled);
    CHECK_FALSE(report->aborted);
    CHECK(report->executed_count == 3u);
    CHECK(trace == std::vector<Str>{"before", "main_a", "after"});

    trace.clear();
    HookRegistry aborting;
    REQUIRE(aborting
                .register_hook<DamageCtx>("abort.main", {"abort_main", "mod_a", HookPhase::Main, 0},
                                          [&](DamageCtx&) -> Expected<HookControl, Str> {
                                              trace.emplace_back("abort_main");
                                              return HookControl::AbortAll;
                                          })
                .has_value());
    REQUIRE(aborting
                .register_hook<DamageCtx>("abort.main", {"after", "mod_a", HookPhase::After, 0},
                                          [&](DamageCtx&) { trace.emplace_back("unexpected_after"); })
                .has_value());

    DamageCtx abort_ctx{};
    auto abort_report = aborting.dispatch("abort.main", abort_ctx);
    REQUIRE(abort_report.has_value());
    CHECK(abort_report->cancelled);
    CHECK(abort_report->aborted);
    CHECK(abort_report->executed_count == 1u);
    CHECK(trace == std::vector<Str>{"abort_main"});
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
    CHECK(rep1->failures[0].handler_id == "thrower");
    CHECK(rep1->failures[0].mod_id == "buggy_mod");
    CHECK(rep1->failures[0].message == "boom");
    CHECK(rep1->failures[1].handler_id == "err_return");
    CHECK(rep1->failures[1].mod_id == "flaky_mod");
    CHECK(rep1->failures[1].message == "soft failure");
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

TEST_CASE("hook_registry: dynamic API shares cancellation, ordering, and failure contracts") {
    HookRegistry hooks;

    REQUIRE(hooks
                .register_dynamic("dyn.cancel", {"after", "mod_a", HookPhase::After, 0},
                                  [](HookPayload& p) -> Expected<HookControl, Str> {
                                      p.value += 10.0;
                                      return HookControl::Continue;
                                  })
                .has_value());
    REQUIRE(hooks
                .register_dynamic("dyn.cancel", {"cancel", "mod_a", HookPhase::Main, 0},
                                  [](HookPayload& p) -> Expected<HookControl, Str> {
                                      p.value += 1.0;
                                      return HookControl::Cancel;
                                  })
                .has_value());
    REQUIRE(hooks
                .register_dynamic("dyn.cancel", {"skipped", "mod_a", HookPhase::Main, 1},
                                  [](HookPayload& p) -> Expected<HookControl, Str> {
                                      p.value += 100.0;
                                      return HookControl::Continue;
                                  })
                .has_value());

    HookPayload cancelled{};
    cancelled.value = 1.0;
    auto cancel_report = hooks.dispatch_dynamic("dyn.cancel", cancelled);
    CHECK(cancel_report.cancelled);
    CHECK_FALSE(cancel_report.aborted);
    CHECK(cancel_report.executed_count == 2u);
    CHECK(cancelled.value == doctest::Approx(12.0));
    CHECK(cancelled.cancelled);

    REQUIRE(hooks
                .register_dynamic(
                    "dyn.fail", {"boom", "mod_b", HookPhase::Main, 0},
                    [](HookPayload&) -> Expected<HookControl, Str> { return std::unexpected(Str{"bad payload"}); })
                .has_value());

    HookPayload failed{};
    auto fail_report = hooks.dispatch_dynamic("dyn.fail", failed);
    CHECK_FALSE(fail_report.ok());
    REQUIRE(fail_report.failures.size() == 1u);
    CHECK(fail_report.failures[0].hook_name == "dyn.fail");
    CHECK(fail_report.failures[0].handler_id == "boom");
    CHECK(fail_report.failures[0].mod_id == "mod_b");
    CHECK(fail_report.failures[0].message == "bad payload");

    // Typed and dynamic registrations share one channel/type contract.
    CHECK_FALSE(hooks.register_hook<DamageCtx>("dyn.fail", {"typed", "mod_c", HookPhase::Main, 0}, [](DamageCtx&) {})
                    .has_value());
    DamageCtx typed_wrong{};
    CHECK_FALSE(hooks.dispatch("dyn.fail", typed_wrong).has_value());
}

TEST_CASE("hook_registry: mod-scoped identities, deterministic ordering, and stale guards") {
    HookRegistry hooks;
    std::vector<Str> order;

    REQUIRE(hooks
                .register_hook<DamageCtx>("ordered", {"zeta", "mod_b", HookPhase::Main, 0},
                                          [&](DamageCtx&) { order.emplace_back("mod_b:zeta"); })
                .has_value());
    REQUIRE(hooks
                .register_hook<DamageCtx>("ordered", {"beta", "mod_a", HookPhase::Main, 0},
                                          [&](DamageCtx&) { order.emplace_back("mod_a:beta"); })
                .has_value());
    REQUIRE(hooks
                .register_hook<DamageCtx>("ordered", {"alpha", "mod_a", HookPhase::Main, 0},
                                          [&](DamageCtx&) { order.emplace_back("mod_a:alpha"); })
                .has_value());
    CHECK(hooks.handler_count("ordered") == 3u);

    DamageCtx ordered{};
    REQUIRE(hooks.dispatch("ordered", ordered).has_value());
    REQUIRE(order.size() == 3u);
    CHECK(order[0] == "mod_a:alpha");
    CHECK(order[1] == "mod_a:beta");
    CHECK(order[2] == "mod_b:zeta");

    // Same handler id in different mods coexists; legacy id-only operations reject ambiguity.
    REQUIRE(hooks
                .register_hook<DamageCtx>("ambiguous", {"shared", "mod_a", HookPhase::Main, 0},
                                          [](DamageCtx& ctx) { ctx.damage += 1; })
                .has_value());
    REQUIRE(hooks
                .register_hook<DamageCtx>("ambiguous", {"shared", "mod_b", HookPhase::Main, 0},
                                          [](DamageCtx& ctx) { ctx.damage += 2; })
                .has_value());
    CHECK_FALSE(hooks.unregister("ambiguous", "shared"));
    CHECK_FALSE(hooks.set_enabled("ambiguous", "shared", false));
    CHECK(hooks.handler_count("ambiguous") == 2u);

    DamageCtx ambiguous{};
    REQUIRE(hooks.dispatch("ambiguous", ambiguous).has_value());
    CHECK(ambiguous.damage == 3);

    CHECK(hooks.set_enabled("ambiguous", "mod_a", "shared", false));
    DamageCtx disabled_a{};
    REQUIRE(hooks.dispatch("ambiguous", disabled_a).has_value());
    CHECK(disabled_a.damage == 2);
    CHECK(hooks.unregister("ambiguous", "mod_a", "shared"));
    CHECK(hooks.handler_count("ambiguous") == 1u);
    CHECK(hooks.unregister("ambiguous", "shared"));
    CHECK(hooks.handler_count("ambiguous") == 0u);

    // Scoped guards bind to one mod-scoped registration and one generation.
    {
        auto scoped_a = hooks.register_scoped<DamageCtx>("scoped", {"dup", "mod_a", HookPhase::Main, 0},
                                                         [](DamageCtx& ctx) -> Expected<HookControl, Str> {
                                                             ctx.damage += 10;
                                                             return HookControl::Continue;
                                                         });
        REQUIRE(scoped_a.has_value());
        auto scoped_b = hooks.register_scoped<DamageCtx>("scoped", {"dup", "mod_b", HookPhase::Main, 0},
                                                         [](DamageCtx& ctx) -> Expected<HookControl, Str> {
                                                             ctx.damage += 20;
                                                             return HookControl::Continue;
                                                         });
        REQUIRE(scoped_b.has_value());
        CHECK(hooks.handler_count("scoped") == 2u);
        scoped_a->reset();
        CHECK(hooks.handler_count("scoped") == 1u);
        DamageCtx scoped{};
        REQUIRE(hooks.dispatch("scoped", scoped).has_value());
        CHECK(scoped.damage == 20);
    }
    CHECK(hooks.handler_count("scoped") == 0u);

    // Overwriting a same-identity registration makes the old guard stale.
    {
        auto old_guard = hooks.register_scoped<DamageCtx>("replace", {"dup", "mod_a", HookPhase::Main, 0},
                                                          [](DamageCtx& ctx) -> Expected<HookControl, Str> {
                                                              ctx.damage += 100;
                                                              return HookControl::Continue;
                                                          });
        REQUIRE(old_guard.has_value());
        REQUIRE(hooks
                    .register_hook<DamageCtx>("replace", {"dup", "mod_a", HookPhase::Main, 0},
                                              [](DamageCtx& ctx) { ctx.damage += 7; })
                    .has_value());
    }
    DamageCtx replaced{};
    REQUIRE(hooks.dispatch("replace", replaced).has_value());
    CHECK(replaced.damage == 7);
    CHECK(hooks.handler_count("replace") == 1u);

    // A guard whose registry has been destroyed is inert on reset and destruction.
    HookGuard outlived;
    {
        HookRegistry temporary;
        auto scoped = temporary.register_scoped<DamageCtx>(
            "lifetime", {"life", "mod_a", HookPhase::Main, 0},
            [](DamageCtx&) -> Expected<HookControl, Str> { return HookControl::Continue; });
        REQUIRE(scoped.has_value());
        outlived = std::move(*scoped);
        CHECK(outlived.active());
    }
    CHECK_FALSE(outlived.active());
    outlived.reset();
    CHECK_FALSE(outlived.active());

    // Clearing the registry does not let an older guard remove a later replacement.
    HookGuard cleared_guard;
    {
        HookRegistry temporary;
        auto scoped = temporary.register_scoped<DamageCtx>("cleared", {"dup", "mod_a", HookPhase::Main, 0},
                                                           [](DamageCtx& ctx) -> Expected<HookControl, Str> {
                                                               ctx.damage += 1;
                                                               return HookControl::Continue;
                                                           });
        REQUIRE(scoped.has_value());
        cleared_guard = std::move(*scoped);
        temporary.clear();
        REQUIRE(temporary
                    .register_hook<DamageCtx>("cleared", {"dup", "mod_a", HookPhase::Main, 0},
                                              [](DamageCtx& ctx) { ctx.damage += 2; })
                    .has_value());
        cleared_guard.reset();
        CHECK(temporary.handler_count("cleared") == 1u);
        DamageCtx after_clear{};
        REQUIRE(temporary.dispatch("cleared", after_clear).has_value());
        CHECK(after_clear.damage == 2);
    }
}

TEST_CASE("hook_registry: dispatch mutation safety and reentrant guard") {
    HookRegistry hooks;
    std::vector<Str> trace;

    HookGuard guard_b;
    auto first = hooks.register_scoped<DamageCtx>("combat.safe", {"a", "mod_a", HookPhase::Main, 0},
                                                  [&](DamageCtx&) -> Expected<HookControl, Str> {
                                                      trace.emplace_back("a");
                                                      guard_b.reset();
                                                      return HookControl::Continue;
                                                  });
    REQUIRE(first.has_value());
    auto second = hooks.register_scoped<DamageCtx>("combat.safe", {"b", "mod_b", HookPhase::Main, 1},
                                                   [&](DamageCtx&) -> Expected<HookControl, Str> {
                                                       trace.emplace_back("b");
                                                       return HookControl::Continue;
                                                   });
    REQUIRE(second.has_value());
    guard_b = std::move(*second);

    DamageCtx safe{};
    auto safe_report = hooks.dispatch("combat.safe", safe);
    REQUIRE(safe_report.has_value());
    CHECK(safe_report->ok());
    CHECK(safe_report->executed_count == 1u);
    REQUIRE(trace.size() == 1u);
    CHECK(trace[0] == "a");
    CHECK(hooks.handler_count("combat.safe") == 1u);

    // Self-unregistration during dispatch keeps the active callable alive until unwind.
    HookGuard* self_guard = nullptr;
    std::vector<Str> self_trace;
    {
        auto scoped = hooks.register_scoped<DamageCtx>("combat.self", {"self", "mod_a", HookPhase::Main, 0},
                                                       [&](DamageCtx&) -> Expected<HookControl, Str> {
                                                           self_guard->reset();
                                                           self_trace.emplace_back("self");
                                                           return HookControl::Continue;
                                                       });
        REQUIRE(scoped.has_value());
        self_guard = &*scoped;
        DamageCtx self_ctx{};
        auto self_report = hooks.dispatch("combat.self", self_ctx);
        REQUIRE(self_report.has_value());
        CHECK(self_report->ok());
        CHECK(self_report->executed_count == 1u);
        CHECK_FALSE(scoped->active());
    }
    REQUIRE(self_trace.size() == 1u);
    CHECK(self_trace[0] == "self");
    CHECK(hooks.handler_count("combat.self") == 0u);

    // Reentrant structural edits are rejected while the dispatch frame is active.
    bool edits_rejected = false;
    auto editor = hooks.register_scoped<DamageCtx>(
        "combat.edit", {"editor", "mod_a", HookPhase::Main, 0}, [&](DamageCtx&) -> Expected<HookControl, Str> {
            const auto added =
                hooks.register_hook<DamageCtx>("combat.edit", {"new", "mod_b", HookPhase::Main, 1}, [](DamageCtx&) {});
            const bool removed = hooks.unregister("combat.edit", "editor");
            const bool toggled = hooks.set_enabled("combat.edit", "editor", false);
            const usize removed_mod = hooks.unregister_mod("mod_b");
            edits_rejected = !added.has_value() && !removed && !toggled && removed_mod == 0u;
            return HookControl::Continue;
        });
    REQUIRE(editor.has_value());
    DamageCtx edit_ctx{};
    auto edit_report = hooks.dispatch("combat.edit", edit_ctx);
    REQUIRE(edit_report.has_value());
    CHECK(edit_report->ok());
    CHECK(edits_rejected);
    CHECK(hooks.handler_count("combat.edit") == 1u);

    // Clear issued from a callback is applied only after the dispatch frame unwinds.
    auto clearer = hooks.register_scoped<DamageCtx>("combat.clear", {"clearer", "mod_a", HookPhase::Main, 0},
                                                    [&](DamageCtx&) -> Expected<HookControl, Str> {
                                                        hooks.clear();
                                                        return HookControl::Continue;
                                                    });
    REQUIRE(clearer.has_value());
    REQUIRE(hooks.register_hook<DamageCtx>("combat.clear", {"other", "mod_b", HookPhase::Main, 1}, [](DamageCtx&) {})
                .has_value());
    DamageCtx clear_ctx{};
    auto clear_report = hooks.dispatch("combat.clear", clear_ctx);
    REQUIRE(clear_report.has_value());
    CHECK(clear_report->ok());
    CHECK(clear_report->executed_count == 1u);
    CHECK(hooks.handler_count("combat.clear") == 0u);
    CHECK(hooks.hook_names().empty());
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
    CHECK(r1.failures[0].trigger_id == "broken_trigger");
    CHECK(r1.failures[0].mod_id == "buggy_mod");
    CHECK(r1.failures[0].message == "action threw: trigger crash");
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
