#include <openbof3/modding/trigger_registry.hpp>

#include <doctest/doctest.h>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;

[[nodiscard]] TriggerSpec spec(Str id, Str mod_id, Str event_name = "test.event", i32 priority = 0, bool once = false,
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

    REQUIRE(triggers.register_trigger(spec("shared", "mod_b"), TriggerCondition::always(), record("mod_b:shared"))
                .has_value());
    REQUIRE(triggers.register_trigger(spec("shared", "native"), TriggerCondition::always(), record("native:shared"))
                .has_value());
    REQUIRE(triggers.register_trigger(spec("shared", "mod_a"), TriggerCondition::always(), record("mod_a:shared"))
                .has_value());
    REQUIRE(
        triggers.register_trigger(spec("zeta", "mod_a"), TriggerCondition::always(), record("mod_a:zeta")).has_value());
    REQUIRE(triggers.register_trigger(spec("alpha", "mod_a"), TriggerCondition::always(), record("mod_a:alpha"))
                .has_value());
    REQUIRE(
        triggers.register_trigger(spec("high", "mod_a", "test.event", 5), TriggerCondition::always(), record("high"))
            .has_value());
    REQUIRE(triggers.register_trigger(spec("low", "mod_a", "test.event", -5), TriggerCondition::always(), record("low"))
                .has_value());

    CHECK(triggers.count() == 7u);
    CHECK(triggers.count_for_event("test.event") == 7u);

    // Scoped identity is ordered (mod_id, trigger_id); reversed arguments never match.
    CHECK_FALSE(triggers.unregister("shared", "mod_a"));
    CHECK_FALSE(triggers.set_enabled("shared", "mod_b", false));
    CHECK_FALSE(triggers.reset("shared", "mod_b"));
    CHECK(triggers.count() == 7u);

    auto report = triggers.fire("test.event", {}, 1);
    CHECK(report.ok());
    CHECK(report.fired_count == 7u);
    const std::vector<Str> expected{
        "low", "mod_a:alpha", "mod_a:shared", "mod_a:zeta", "mod_b:shared", "native:shared", "high",
    };
    CHECK(order == expected);

    // Bare ids are ambiguous while multiple mods own the id; they fail closed.
    CHECK_FALSE(triggers.unregister("shared"));
    CHECK(triggers.count() == 7u);

    CHECK(triggers.unregister("low"));
    CHECK_FALSE(triggers.unregister("low"));
    CHECK(triggers.count() == 6u);

    CHECK(triggers.unregister_scoped("mod_b", "shared"));
    CHECK_FALSE(triggers.unregister_scoped("mod_b", "shared"));
    CHECK_FALSE(triggers.unregister("shared"));
    CHECK(triggers.count() == 5u);

    CHECK(triggers.unregister("mod_a", "shared"));
    CHECK(triggers.count() == 4u);

    // Native registration survived the mod removals and is now unambiguous.
    CHECK(triggers.unregister("shared"));
    CHECK(triggers.count() == 3u);

    order.clear();
    auto remaining = triggers.fire("test.event", {}, 2);
    CHECK(remaining.ok());
    CHECK(remaining.fired_count == 3u);
    CHECK(order == std::vector<Str>{"mod_a:alpha", "mod_a:zeta", "high"});
}

TEST_CASE("trigger_registry: scoped enable reset and unambiguous legacy API") {
    TriggerRegistry triggers;
    REQUIRE(triggers
                .register_trigger(spec("shared", "mod_a", "test.event", 0, true), TriggerCondition::always(),
                                  [](TriggerContext&) {})
                .has_value());
    REQUIRE(triggers
                .register_trigger(spec("shared", "mod_b", "test.event", 0, true), TriggerCondition::always(),
                                  [](TriggerContext&) {})
                .has_value());
    REQUIRE(triggers
                .register_trigger(spec("unique", "native", "unique.event"), TriggerCondition::always(),
                                  [](TriggerContext&) {})
                .has_value());

    auto first = triggers.fire("test.event", {}, 1);
    CHECK(first.fired_count == 2u);

    // Ambiguous bare operations do not guess an owner.
    CHECK_FALSE(triggers.reset("shared"));
    CHECK_FALSE(triggers.set_enabled("shared", false));

    CHECK(triggers.reset_scoped("mod_a", "shared"));
    CHECK(triggers.set_enabled_scoped("mod_b", "shared", false));

    auto second = triggers.fire("test.event", {}, 2);
    CHECK(second.fired_count == 1u);
    REQUIRE(second.fired_ids.size() == 1u);
    CHECK(second.fired_ids[0] == "shared");

    CHECK(triggers.set_enabled("unique", false));
    auto third = triggers.fire("unique.event", {}, 3);
    CHECK(third.fired_count == 0u);
    CHECK(triggers.set_enabled("mod_b", "shared", true));
    CHECK(triggers.reset("mod_b", "shared"));
    auto fourth = triggers.fire("test.event", {}, 4);
    CHECK(fourth.fired_count == 1u);
}

TEST_CASE("trigger_registry: callbacks may unregister reload or clear during dispatch") {
    {
        TriggerRegistry triggers;
        std::vector<Str> ran;

        REQUIRE(triggers
                    .register_trigger(spec("self", "mod_a", "test.event", 0), TriggerCondition::always(),
                                      [&](TriggerContext&) {
                                          ran.emplace_back("self");
                                          CHECK(triggers.unregister_scoped("mod_a", "self"));
                                          CHECK(triggers.count() == 3u);
                                      })
                    .has_value());
        REQUIRE(triggers
                    .register_trigger(spec("killer", "mod_a", "test.event", 1), TriggerCondition::always(),
                                      [&](TriggerContext&) {
                                          ran.emplace_back("killer");
                                          CHECK(triggers.unregister("victim"));
                                          CHECK(triggers.count() == 2u);
                                      })
                    .has_value());
        REQUIRE(triggers
                    .register_trigger(spec("victim", "mod_b", "test.event", 2), TriggerCondition::always(),
                                      [&](TriggerContext&) { ran.emplace_back("victim"); })
                    .has_value());
        REQUIRE(triggers
                    .register_trigger(spec("tail", "mod_c", "test.event", 3), TriggerCondition::always(),
                                      [&](TriggerContext&) { ran.emplace_back("tail"); })
                    .has_value());

        auto report = triggers.fire("test.event", {}, 1);
        CHECK(report.ok());
        CHECK(report.fired_count == 3u);
        CHECK(ran == std::vector<Str>{"self", "killer", "tail"});
        CHECK(triggers.count() == 2u);
        CHECK(triggers.count_for_event("test.event") == 2u);
    }

    {
        TriggerRegistry triggers;
        std::vector<Str> ran;
        bool replacement_fired = false;

        REQUIRE(triggers
                    .register_trigger(spec("reloader", "loader", "reload.event", 0), TriggerCondition::always(),
                                      [&](TriggerContext&) {
                                          ran.emplace_back("reloader");
                                          CHECK(triggers.unregister_mod("loader") == 1u);
                                          REQUIRE(
                                              triggers
                                                  .register_trigger(spec("reloader", "loader", "reload.event", 0),
                                                                    TriggerCondition::always(),
                                                                    [&](TriggerContext&) { replacement_fired = true; })
                                                  .has_value());
                                      })
                    .has_value());
        REQUIRE(triggers
                    .register_trigger(spec("observer", "other", "reload.event", 1), TriggerCondition::always(),
                                      [&](TriggerContext&) { ran.emplace_back("observer"); })
                    .has_value());

        auto reload_report = triggers.fire("reload.event", {}, 2);
        CHECK(reload_report.ok());
        CHECK(reload_report.fired_count == 2u);
        CHECK(ran == std::vector<Str>{"reloader", "observer"});
        CHECK_FALSE(replacement_fired);
        CHECK(triggers.count() == 2u);
        CHECK(triggers.count_for_event("reload.event") == 2u);

        ran.clear();
        auto next_report = triggers.fire("reload.event", {}, 3);
        CHECK(next_report.ok());
        CHECK(next_report.fired_count == 2u);
        CHECK(replacement_fired);
        CHECK(ran == std::vector<Str>{"observer"});
        CHECK(triggers.count() == 2u);
    }

    {
        TriggerRegistry triggers;
        bool action_ran = false;
        REQUIRE(triggers
                    .register_trigger(spec("conditional", "guard"),
                                      TriggerCondition::custom([&](const TriggerContext&) {
                                          CHECK(triggers.unregister_scoped("guard", "conditional"));
                                          return true;
                                      }),
                                      [&](TriggerContext&) { action_ran = true; })
                    .has_value());
        auto report = triggers.fire("test.event", {}, 4);
        CHECK(report.ok());
        CHECK_FALSE(action_ran);
        CHECK(report.evaluated_count == 1u);
        CHECK(report.fired_count == 0u);
        CHECK(triggers.count() == 0u);
    }

    {
        TriggerRegistry triggers;
        std::vector<Str> ran;
        REQUIRE(triggers
                    .register_trigger(spec("clearer", "guard", "test.event", -1), TriggerCondition::always(),
                                      [&](TriggerContext&) {
                                          ran.emplace_back("clearer");
                                          triggers.clear();
                                          CHECK(triggers.count() == 0u);
                                      })
                    .has_value());
        REQUIRE(triggers
                    .register_trigger(spec("other", "native", "test.event", 0), TriggerCondition::always(),
                                      [&](TriggerContext&) { ran.emplace_back("other"); })
                    .has_value());

        auto clear_report = triggers.fire("test.event", {}, 5);
        CHECK(clear_report.ok());
        CHECK(clear_report.fired_count == 1u);
        CHECK(ran == std::vector<Str>{"clearer"});
        CHECK(triggers.count() == 0u);
        CHECK(triggers.count_for_event("test.event") == 0u);

        REQUIRE(triggers
                    .register_trigger(spec("fresh", "native"), TriggerCondition::always(),
                                      [&](TriggerContext&) { ran.emplace_back("fresh"); })
                    .has_value());
        auto fresh_report = triggers.fire("test.event", {}, 6);
        CHECK(fresh_report.ok());
        CHECK(fresh_report.fired_count == 1u);
        CHECK(ran == std::vector<Str>{"clearer", "fresh"});
    }
}

TEST_CASE("trigger_registry: remaining declarative conditions evaluate") {
    TriggerContext ctx{};
    ctx.event_name = "probe";
    ctx.data.insert_or_assign("score", PrototypeValue{i64{5}});
    ctx.data.insert_or_assign("name", PrototypeValue{Str{"hero"}});

    CHECK(TriggerCondition::field_exists("score").evaluate(ctx));
    CHECK_FALSE(TriggerCondition::field_exists("missing").evaluate(ctx));
    CHECK(TriggerCondition::field_not_equals("score", PrototypeValue{i64{6}}).evaluate(ctx));
    CHECK_FALSE(TriggerCondition::field_not_equals("score", PrototypeValue{i64{5}}).evaluate(ctx));
    CHECK(TriggerCondition::field_not_equals("missing", PrototypeValue{i64{5}}).evaluate(ctx));
    CHECK(TriggerCondition::field_equals("score", PrototypeValue{f64{5.0}}).evaluate(ctx));
    CHECK(TriggerCondition::field_lte("score", 5.0).evaluate(ctx));
    CHECK_FALSE(TriggerCondition::field_lte("score", 4.0).evaluate(ctx));
    CHECK(TriggerCondition::any_of({
                                       TriggerCondition::field_equals("score", PrototypeValue{i64{0}}),
                                       TriggerCondition::field_exists("name"),
                                   })
              .evaluate(ctx));
    CHECK_FALSE(TriggerCondition::any_of({TriggerCondition::field_exists("missing")}).evaluate(ctx));
    CHECK(TriggerCondition::negate(TriggerCondition::field_exists("missing")).evaluate(ctx));
    CHECK(TriggerCondition::custom([](const TriggerContext& c) { return c.data.contains("name"); }).evaluate(ctx));
}

TEST_CASE("trigger_registry: once cooldown conditions error isolation and instance isolation") {
    TriggerRegistry triggers;
    TriggerRegistry other;
    std::vector<Str> order;

    REQUIRE(triggers
                .register_trigger(spec("quest_reward", "mod_a", "area.entered", 10, true),
                                  TriggerCondition::all_of({
                                      TriggerCondition::field_equals("area", Str{"shrine"}),
                                      TriggerCondition::field_gte("party_level", 5.0),
                                  }),
                                  [&](TriggerContext&) { order.emplace_back("quest_reward"); })
                .has_value());
    REQUIRE(triggers
                .register_trigger(spec("ambient_chime", "mod_b", "area.entered", -5, false, 3),
                                  TriggerCondition::always(),
                                  [&](TriggerContext&) { order.emplace_back("ambient_chime"); })
                .has_value());
    REQUIRE(
        triggers
            .register_trigger(spec("broken_trigger", "buggy_mod", "area.entered", 0), TriggerCondition::always(),
                              [](TriggerContext&) -> Expected<void, Str> { throw std::runtime_error("trigger crash"); })
            .has_value());

    PrototypeFieldMap low;
    low.insert_or_assign("area", PrototypeValue{Str{"shrine"}});
    low.insert_or_assign("party_level", PrototypeValue{i64{3}});
    auto r1 = triggers.fire("area.entered", low, 10);
    CHECK_FALSE(r1.ok());
    CHECK(r1.failures.size() == 1u);
    CHECK(r1.fired_count == 1u);
    CHECK(order == std::vector<Str>{"ambient_chime"});

    PrototypeFieldMap high;
    high.insert_or_assign("area", PrototypeValue{Str{"shrine"}});
    high.insert_or_assign("party_level", PrototypeValue{i64{7}});
    auto r2 = triggers.fire("area.entered", high, 11);
    CHECK(r2.fired_count == 1u);
    REQUIRE(r2.fired_ids.size() == 1u);
    CHECK(r2.fired_ids[0] == "quest_reward");

    auto r3 = triggers.fire("area.entered", high, 13);
    CHECK(r3.fired_count == 1u);
    REQUIRE(r3.fired_ids.size() == 1u);
    CHECK(r3.fired_ids[0] == "ambient_chime");

    CHECK(triggers.unregister_mod("buggy_mod") == 1u);
    CHECK(other.count() == 0u);
    CHECK(triggers.count() == 2u);
}

} // namespace
