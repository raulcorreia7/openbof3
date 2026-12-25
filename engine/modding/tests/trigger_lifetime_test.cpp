#include <openbof/modding/trigger_registry.hpp>

#include <doctest/doctest.h>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using namespace openbof;
using namespace openbof::modding;

[[nodiscard]] TriggerSpec Spec(Str id, Str mod_id, Str event_name = "test.event", i32 priority = 0, bool once = false,
                               u32 cooldown_ticks = 0) {
    TriggerSpec out;
    out.id = std::move(id);
    out.mod_id = std::move(mod_id);
    out.event_name = std::move(event_name);
    out.priority = priority;
    out.once = once;
    out.cooldown_ticks = cooldown_ticks;
    return out;
}

TEST_CASE("trigger_registry: duplicate ids are scoped per mod and ordered deterministically") {
    TriggerRegistry triggers;
    std::vector<Str> order;
    auto record = [&](Str key) { return [&order, key = std::move(key)](TriggerContext&) { order.push_back(key); }; };

    REQUIRE(triggers.RegisterTrigger(Spec("shared", "mod_b"), TriggerCondition::Always(), record("mod_b:shared"))
                .has_value());
    REQUIRE(triggers.RegisterTrigger(Spec("shared", "native"), TriggerCondition::Always(), record("native:shared"))
                .has_value());
    REQUIRE(triggers.RegisterTrigger(Spec("shared", "mod_a"), TriggerCondition::Always(), record("mod_a:shared"))
                .has_value());
    REQUIRE(
        triggers.RegisterTrigger(Spec("zeta", "mod_a"), TriggerCondition::Always(), record("mod_a:zeta")).has_value());
    REQUIRE(triggers.RegisterTrigger(Spec("alpha", "mod_a"), TriggerCondition::Always(), record("mod_a:alpha"))
                .has_value());
    REQUIRE(triggers.RegisterTrigger(Spec("high", "mod_a", "test.event", 5), TriggerCondition::Always(), record("high"))
                .has_value());
    REQUIRE(triggers.RegisterTrigger(Spec("low", "mod_a", "test.event", -5), TriggerCondition::Always(), record("low"))
                .has_value());

    CHECK(triggers.Count() == 7u);
    CHECK(triggers.CountForEvent("test.event") == 7u);

    // Scoped identity is ordered (mod_id, trigger_id); reversed arguments never match.
    CHECK_FALSE(triggers.Unregister("shared", "mod_a"));
    CHECK_FALSE(triggers.SetEnabled("shared", "mod_b", false));
    CHECK_FALSE(triggers.Reset("shared", "mod_b"));
    CHECK(triggers.Count() == 7u);

    auto report = triggers.Fire("test.event", {}, 1);
    CHECK(report.Ok());
    CHECK(report.fired_count == 7u);
    const std::vector<Str> expected{
        "low", "mod_a:alpha", "mod_a:shared", "mod_a:zeta", "mod_b:shared", "native:shared", "high",
    };
    CHECK(order == expected);

    // Bare ids are ambiguous while multiple mods own the id; they fail closed.
    CHECK_FALSE(triggers.Unregister("shared"));
    CHECK(triggers.Count() == 7u);

    CHECK(triggers.Unregister("low"));
    CHECK_FALSE(triggers.Unregister("low"));
    CHECK(triggers.Count() == 6u);

    CHECK(triggers.UnregisterScoped("mod_b", "shared"));
    CHECK_FALSE(triggers.UnregisterScoped("mod_b", "shared"));
    CHECK_FALSE(triggers.Unregister("shared"));
    CHECK(triggers.Count() == 5u);

    CHECK(triggers.Unregister("mod_a", "shared"));
    CHECK(triggers.Count() == 4u);

    // Native registration survived the mod removals and is now unambiguous.
    CHECK(triggers.Unregister("shared"));
    CHECK(triggers.Count() == 3u);

    order.clear();
    auto remaining = triggers.Fire("test.event", {}, 2);
    CHECK(remaining.Ok());
    CHECK(remaining.fired_count == 3u);
    CHECK(order == std::vector<Str>{"mod_a:alpha", "mod_a:zeta", "high"});
}

TEST_CASE("trigger_registry: scoped enable reset and unambiguous legacy API") {
    TriggerRegistry triggers;
    REQUIRE(triggers
                .RegisterTrigger(Spec("shared", "mod_a", "test.event", 0, true), TriggerCondition::Always(),
                                 [](TriggerContext&) {})
                .has_value());
    REQUIRE(triggers
                .RegisterTrigger(Spec("shared", "mod_b", "test.event", 0, true), TriggerCondition::Always(),
                                 [](TriggerContext&) {})
                .has_value());
    REQUIRE(triggers
                .RegisterTrigger(Spec("unique", "native", "unique.event"), TriggerCondition::Always(),
                                 [](TriggerContext&) {})
                .has_value());

    auto first = triggers.Fire("test.event", {}, 1);
    CHECK(first.fired_count == 2u);

    // Ambiguous bare operations do not guess an owner.
    CHECK_FALSE(triggers.Reset("shared"));
    CHECK_FALSE(triggers.SetEnabled("shared", false));

    CHECK(triggers.ResetScoped("mod_a", "shared"));
    CHECK(triggers.SetEnabledScoped("mod_b", "shared", false));

    auto second = triggers.Fire("test.event", {}, 2);
    CHECK(second.fired_count == 1u);
    REQUIRE(second.fired_ids.size() == 1u);
    CHECK(second.fired_ids[0] == "shared");

    CHECK(triggers.SetEnabled("unique", false));
    auto third = triggers.Fire("unique.event", {}, 3);
    CHECK(third.fired_count == 0u);
    CHECK(triggers.SetEnabled("mod_b", "shared", true));
    CHECK(triggers.Reset("mod_b", "shared"));
    auto fourth = triggers.Fire("test.event", {}, 4);
    CHECK(fourth.fired_count == 1u);
}

TEST_CASE("trigger_registry: callbacks may unregister reload or clear during dispatch") {
    {
        TriggerRegistry triggers;
        std::vector<Str> ran;

        REQUIRE(triggers
                    .RegisterTrigger(Spec("self", "mod_a", "test.event", 0), TriggerCondition::Always(),
                                     [&](TriggerContext&) {
                                         ran.emplace_back("self");
                                         CHECK(triggers.UnregisterScoped("mod_a", "self"));
                                         CHECK(triggers.Count() == 3u);
                                     })
                    .has_value());
        REQUIRE(triggers
                    .RegisterTrigger(Spec("killer", "mod_a", "test.event", 1), TriggerCondition::Always(),
                                     [&](TriggerContext&) {
                                         ran.emplace_back("killer");
                                         CHECK(triggers.Unregister("victim"));
                                         CHECK(triggers.Count() == 2u);
                                     })
                    .has_value());
        REQUIRE(triggers
                    .RegisterTrigger(Spec("victim", "mod_b", "test.event", 2), TriggerCondition::Always(),
                                     [&](TriggerContext&) { ran.emplace_back("victim"); })
                    .has_value());
        REQUIRE(triggers
                    .RegisterTrigger(Spec("tail", "mod_c", "test.event", 3), TriggerCondition::Always(),
                                     [&](TriggerContext&) { ran.emplace_back("tail"); })
                    .has_value());

        auto report = triggers.Fire("test.event", {}, 1);
        CHECK(report.Ok());
        CHECK(report.fired_count == 3u);
        CHECK(ran == std::vector<Str>{"self", "killer", "tail"});
        CHECK(triggers.Count() == 2u);
        CHECK(triggers.CountForEvent("test.event") == 2u);
    }

    {
        TriggerRegistry triggers;
        std::vector<Str> ran;
        bool replacement_fired = false;

        REQUIRE(triggers
                    .RegisterTrigger(Spec("reloader", "loader", "reload.event", 0), TriggerCondition::Always(),
                                     [&](TriggerContext&) {
                                         ran.emplace_back("reloader");
                                         CHECK(triggers.UnregisterMod("loader") == 1u);
                                         REQUIRE(
                                             triggers
                                                 .RegisterTrigger(Spec("reloader", "loader", "reload.event", 0),
                                                                  TriggerCondition::Always(),
                                                                  [&](TriggerContext&) { replacement_fired = true; })
                                                 .has_value());
                                     })
                    .has_value());
        REQUIRE(triggers
                    .RegisterTrigger(Spec("observer", "other", "reload.event", 1), TriggerCondition::Always(),
                                     [&](TriggerContext&) { ran.emplace_back("observer"); })
                    .has_value());

        auto reload_report = triggers.Fire("reload.event", {}, 2);
        CHECK(reload_report.Ok());
        CHECK(reload_report.fired_count == 2u);
        CHECK(ran == std::vector<Str>{"reloader", "observer"});
        CHECK_FALSE(replacement_fired);
        CHECK(triggers.Count() == 2u);
        CHECK(triggers.CountForEvent("reload.event") == 2u);

        ran.clear();
        auto next_report = triggers.Fire("reload.event", {}, 3);
        CHECK(next_report.Ok());
        CHECK(next_report.fired_count == 2u);
        CHECK(replacement_fired);
        CHECK(ran == std::vector<Str>{"observer"});
        CHECK(triggers.Count() == 2u);
    }

    {
        TriggerRegistry triggers;
        bool action_ran = false;
        REQUIRE(triggers
                    .RegisterTrigger(Spec("conditional", "guard"), TriggerCondition::Custom([&](const TriggerContext&) {
                                         CHECK(triggers.UnregisterScoped("guard", "conditional"));
                                         return true;
                                     }),
                                     [&](TriggerContext&) { action_ran = true; })
                    .has_value());
        auto report = triggers.Fire("test.event", {}, 4);
        CHECK(report.Ok());
        CHECK_FALSE(action_ran);
        CHECK(report.evaluated_count == 1u);
        CHECK(report.fired_count == 0u);
        CHECK(triggers.Count() == 0u);
    }

    {
        TriggerRegistry triggers;
        std::vector<Str> ran;
        REQUIRE(triggers
                    .RegisterTrigger(Spec("clearer", "guard", "test.event", -1), TriggerCondition::Always(),
                                     [&](TriggerContext&) {
                                         ran.emplace_back("clearer");
                                         triggers.clear();
                                         CHECK(triggers.Count() == 0u);
                                     })
                    .has_value());
        REQUIRE(triggers
                    .RegisterTrigger(Spec("other", "native", "test.event", 0), TriggerCondition::Always(),
                                     [&](TriggerContext&) { ran.emplace_back("other"); })
                    .has_value());

        auto clear_report = triggers.Fire("test.event", {}, 5);
        CHECK(clear_report.Ok());
        CHECK(clear_report.fired_count == 1u);
        CHECK(ran == std::vector<Str>{"clearer"});
        CHECK(triggers.Count() == 0u);
        CHECK(triggers.CountForEvent("test.event") == 0u);

        REQUIRE(triggers
                    .RegisterTrigger(Spec("fresh", "native"), TriggerCondition::Always(),
                                     [&](TriggerContext&) { ran.emplace_back("fresh"); })
                    .has_value());
        auto fresh_report = triggers.Fire("test.event", {}, 6);
        CHECK(fresh_report.Ok());
        CHECK(fresh_report.fired_count == 1u);
        CHECK(ran == std::vector<Str>{"clearer", "fresh"});
    }
}

TEST_CASE("trigger_registry: remaining declarative conditions evaluate") {
    TriggerContext ctx{};
    ctx.event_name = "probe";
    ctx.data.insert_or_assign("score", PrototypeValue{i64{5}});
    ctx.data.insert_or_assign("name", PrototypeValue{Str{"hero"}});

    CHECK(TriggerCondition::FieldExists("score").Evaluate(ctx));
    CHECK_FALSE(TriggerCondition::FieldExists("missing").Evaluate(ctx));
    CHECK(TriggerCondition::FieldNotEquals("score", PrototypeValue{i64{6}}).Evaluate(ctx));
    CHECK_FALSE(TriggerCondition::FieldNotEquals("score", PrototypeValue{i64{5}}).Evaluate(ctx));
    CHECK(TriggerCondition::FieldNotEquals("missing", PrototypeValue{i64{5}}).Evaluate(ctx));
    CHECK(TriggerCondition::FieldEquals("score", PrototypeValue{f64{5.0}}).Evaluate(ctx));
    CHECK(TriggerCondition::FieldLte("score", 5.0).Evaluate(ctx));
    CHECK_FALSE(TriggerCondition::FieldLte("score", 4.0).Evaluate(ctx));
    CHECK(TriggerCondition::AnyOf({
                                      TriggerCondition::FieldEquals("score", PrototypeValue{i64{0}}),
                                      TriggerCondition::FieldExists("name"),
                                  })
              .Evaluate(ctx));
    CHECK_FALSE(TriggerCondition::AnyOf({TriggerCondition::FieldExists("missing")}).Evaluate(ctx));
    CHECK(TriggerCondition::Negate(TriggerCondition::FieldExists("missing")).Evaluate(ctx));
    CHECK(TriggerCondition::Custom([](const TriggerContext& c) { return c.data.contains("name"); }).Evaluate(ctx));
}

TEST_CASE("trigger_registry: once cooldown conditions error isolation and instance isolation") {
    TriggerRegistry triggers;
    TriggerRegistry other;
    std::vector<Str> order;

    REQUIRE(triggers
                .RegisterTrigger(Spec("quest_reward", "mod_a", "area.entered", 10, true),
                                 TriggerCondition::AllOf({
                                     TriggerCondition::FieldEquals("area", Str{"shrine"}),
                                     TriggerCondition::FieldGte("party_level", 5.0),
                                 }),
                                 [&](TriggerContext&) { order.emplace_back("quest_reward"); })
                .has_value());
    REQUIRE(triggers
                .RegisterTrigger(Spec("ambient_chime", "mod_b", "area.entered", -5, false, 3),
                                 TriggerCondition::Always(),
                                 [&](TriggerContext&) { order.emplace_back("ambient_chime"); })
                .has_value());
    REQUIRE(
        triggers
            .RegisterTrigger(Spec("broken_trigger", "buggy_mod", "area.entered", 0), TriggerCondition::Always(),
                             [](TriggerContext&) -> Expected<void, Str> { throw std::runtime_error("trigger crash"); })
            .has_value());

    PrototypeFieldMap low;
    low.insert_or_assign("area", PrototypeValue{Str{"shrine"}});
    low.insert_or_assign("party_level", PrototypeValue{i64{3}});
    auto r1 = triggers.Fire("area.entered", low, 10);
    CHECK_FALSE(r1.Ok());
    CHECK(r1.failures.size() == 1u);
    CHECK(r1.fired_count == 1u);
    CHECK(order == std::vector<Str>{"ambient_chime"});

    PrototypeFieldMap high;
    high.insert_or_assign("area", PrototypeValue{Str{"shrine"}});
    high.insert_or_assign("party_level", PrototypeValue{i64{7}});
    auto r2 = triggers.Fire("area.entered", high, 11);
    CHECK(r2.fired_count == 1u);
    REQUIRE(r2.fired_ids.size() == 1u);
    CHECK(r2.fired_ids[0] == "quest_reward");

    auto r3 = triggers.Fire("area.entered", high, 13);
    CHECK(r3.fired_count == 1u);
    REQUIRE(r3.fired_ids.size() == 1u);
    CHECK(r3.fired_ids[0] == "ambient_chime");

    CHECK(triggers.UnregisterMod("buggy_mod") == 1u);
    CHECK(other.Count() == 0u);
    CHECK(triggers.Count() == 2u);
}

} // namespace
