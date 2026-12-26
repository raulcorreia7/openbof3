#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace sim;
using namespace core::literals;

struct LifecycleProbeEvent {};

TEST_CASE("luau_system_override: competing mods keep order across reload rollback and unload") {
    SimWorld world;
    u32 native_runs = 0;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "native_target"_id, [&](sim::EntityStore&, f64) { ++native_runs; });

    std::vector<f64> ran;
    [[maybe_unused]] auto subscription = world.Events().Subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "ran"_id) ran.push_back(ev.payload);
    });

    {
        LuauHost luau{world};
        REQUIRE(luau.EvalModChunk("mod_a", "control.luau", R"luau(
            assert(systems.replace("native_target", function(dt)
                events.emit("ran", 1)
            end) == true)
        )luau")
                    .has_value());
        REQUIRE(luau.EvalModChunk("mod_b", "control.luau", R"luau(
            assert(systems.replace("native_target", function(dt)
                events.emit("ran", 2)
            end) == true)
        )luau")
                    .has_value());

        world.Tick(1.0 / 60.0);
        CHECK(native_runs == 0u);
        REQUIRE(ran.size() == 1u);
        CHECK(ran[0] == doctest::Approx(2.0));

        // Failed reload restores mod_a's earlier layer with its original activation order.
        auto failed = luau.ReloadMod("mod_a", R"luau(
            assert(systems.replace("native_target", function(dt)
                events.emit("ran", 9)
            end) == true)
            error("reload failure")
        )luau");
        REQUIRE_FALSE(failed.has_value());
        ran.clear();
        world.Tick(1.0 / 60.0);
        CHECK(native_runs == 0u);
        REQUIRE(ran.size() == 1u);
        CHECK(ran[0] == doctest::Approx(2.0));

        // A successful reload also keeps mod_a below later-loaded mod_b.
        REQUIRE(luau.ReloadMod("mod_a", R"luau(
            assert(systems.replace("native_target", function(dt)
                events.emit("ran", 3)
            end) == true)
        )luau")
                    .has_value());
        ran.clear();
        world.Tick(1.0 / 60.0);
        REQUIRE(ran.size() == 1u);
        CHECK(ran[0] == doctest::Approx(2.0));

        // Removing mod_b exposes mod_a's replacement instead of the native system.
        REQUIRE(luau.ReloadMod("mod_b", "saves.set('idle', 'yes')").has_value());
        ran.clear();
        world.Tick(1.0 / 60.0);
        REQUIRE(ran.size() == 1u);
        CHECK(ran[0] == doctest::Approx(3.0));
    }

    ran.clear();
    world.Tick(1.0 / 60.0);
    CHECK(native_runs == 1u);
    CHECK(ran.empty());
}

TEST_CASE("luau_system_override: stacked disables preserve native enabled states") {
    SimWorld world;
    u32 gate_runs = 0;
    u32 pre_runs = 0;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "gate"_id, [&](sim::EntityStore&, f64) { ++gate_runs; });
    world.Scheduler().RegisterSystem(SimPhase::Sim, "pre_disabled"_id, [&](sim::EntityStore&, f64) { ++pre_runs; });
    REQUIRE(world.Scheduler().DisableSystem("pre_disabled"_id));

    std::vector<f64> ran;
    [[maybe_unused]] auto subscription = world.Events().Subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "ran"_id) ran.push_back(ev.payload);
    });

    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("mod_a", "control.luau", R"luau(
        assert(systems.disable("gate") == true)
        assert(systems.replace("pre_disabled", function(dt)
            events.emit("ran", 7)
        end) == true)
    )luau")
                .has_value());
    REQUIRE(luau.EvalModChunk("mod_b", "control.luau", R"luau(
        assert(systems.disable("gate") == true)
    )luau")
                .has_value());

    world.Tick(1.0 / 60.0);
    CHECK(gate_runs == 0u);
    CHECK(pre_runs == 0u);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(7.0));

    // Removing mod_a's layers leaves mod_b's disable stacked and restores the disabled native.
    ran.clear();
    REQUIRE(luau.ReloadMod("mod_a", "saves.set('a', 'idle')").has_value());
    world.Tick(1.0 / 60.0);
    CHECK(gate_runs == 0u);
    CHECK(pre_runs == 0u);
    CHECK(ran.empty());

    // Removing mod_b's disable re-enables the native gate, while pre_disabled stays disabled.
    REQUIRE(luau.ReloadMod("mod_b", "saves.set('b', 'idle')").has_value());
    world.Tick(1.0 / 60.0);
    CHECK(gate_runs == 1u);
    CHECK(pre_runs == 0u);

    // Top-level enable/disable still updates a mod's layer, and reset restores base states.
    REQUIRE(luau.EvalModChunk("mod_c", "control.luau", R"luau(
        assert(systems.disable("gate") == true)
        assert(systems.replace("pre_disabled", function(dt)
            events.emit("ran", 8)
        end) == true)
    )luau")
                .has_value());
    ran.clear();
    world.Tick(1.0 / 60.0);
    CHECK(gate_runs == 1u);
    CHECK(pre_runs == 0u);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(8.0));

    REQUIRE(luau.EvalModChunk("mod_c", "enable", R"luau(
        assert(systems.enable("gate") == true)
    )luau")
                .has_value());
    ran.clear();
    world.Tick(1.0 / 60.0);
    CHECK(gate_runs == 2u);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(8.0));

    luau.Reset();
    ran.clear();
    world.Tick(1.0 / 60.0);
    CHECK(gate_runs == 3u);
    CHECK(pre_runs == 0u);
    CHECK(ran.empty());
}

TEST_CASE("luau_system_override: register preserves native and foreign systems") {
    SimWorld world;
    u32 native_runs = 0;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "native_keep"_id, [&](sim::EntityStore&, f64) { ++native_runs; });

    std::vector<f64> ran;
    [[maybe_unused]] auto subscription = world.Events().Subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "ran"_id) ran.push_back(ev.payload);
    });

    {
        LuauHost luau{world};
        REQUIRE(luau.EvalModChunk("mod_a", "control.luau", R"luau(
            assert(systems.register("Sim", "native_keep", function(dt)
                events.emit("ran", 100)
            end) == false)
            assert(systems.register("Sim", "mod_sys", function(dt)
                events.emit("ran", 1)
            end, 5) == true)
            assert(systems.register("Sim", "mod_sys", function(dt)
                events.emit("ran", 2)
            end, 5) == true)
        )luau")
                    .has_value());
        REQUIRE(luau.EvalModChunk("mod_b", "control.luau", R"luau(
            assert(systems.register("Sim", "mod_sys", function(dt)
                events.emit("ran", 3)
            end, 5) == false)
        )luau")
                    .has_value());

        world.Tick(1.0 / 60.0);
        CHECK(native_runs == 1u);
        REQUIRE(ran.size() == 1u);
        CHECK(ran[0] == doctest::Approx(2.0));

        // Reloading mod_a removes only its own system and leaves the native registration live.
        ran.clear();
        REQUIRE(luau.ReloadMod("mod_a", "saves.set('a', 'idle')").has_value());
        world.Tick(1.0 / 60.0);
        CHECK(native_runs == 2u);
        CHECK(ran.empty());
        CHECK(world.Scheduler().DisableSystem("native_keep"_id));
        CHECK(world.Scheduler().EnableSystem("native_keep"_id));
    }

    world.Tick(1.0 / 60.0);
    CHECK(native_runs == 3u);
}

TEST_CASE("luau_system_override: disable and enable reject callback-time mutation") {
    SimWorld world;
    u32 native_runs = 0;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "target"_id, [&](sim::EntityStore&, f64) { ++native_runs; });

    std::vector<f64> ran;
    [[maybe_unused]] auto subscription = world.Events().Subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "ran"_id) ran.push_back(ev.payload);
    });

    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("guard_mod", "control.luau", R"luau(
        local function rejected(fn)
            local ok = pcall(fn)
            assert(not ok, "expected callback-time mutation rejection")
        end
        events.subscribe("probe", function(payload)
            rejected(function() systems.disable("target") end)
            rejected(function() systems.enable("target") end)
            saves.set("event_guard", "ok")
        end)
        assert(systems.register("Sim", "guard_sys", function(dt)
            rejected(function() systems.disable("target") end)
            rejected(function() systems.enable("target") end)
            events.emit("ran", 10)
        end) == true)
    )luau")
                .has_value());

    // Event callbacks run outside scheduler dispatch and still reject system mutation.
    world.Events().Enqueue(LuauNamedEvent{"probe"_id, 1.0});
    world.Events().Flush();
    REQUIRE(luau.EvalModChunk("guard_mod", "check_event", R"luau(
        assert(saves.get("event_guard") == "ok")
    )luau")
                .has_value());

    world.Tick(1.0 / 60.0);
    CHECK(native_runs == 1u);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(10.0));

    REQUIRE(luau.EvalModChunk("guard_mod", "disable", R"luau(
        assert(systems.disable("target") == true)
    )luau")
                .has_value());
    world.Tick(1.0 / 60.0);
    CHECK(native_runs == 1u);

    REQUIRE(luau.EvalModChunk("guard_mod", "enable", R"luau(
        assert(systems.enable("target") == true)
    )luau")
                .has_value());
    world.Tick(1.0 / 60.0);
    CHECK(native_runs == 2u);
}

TEST_CASE("luau_system_override: foreign overrides survive owner reload and detach") {
    SimWorld world;
    std::vector<f64> ran;
    [[maybe_unused]] auto subscription = world.Events().Subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "ran"_id) ran.push_back(ev.payload);
    });

    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("mod_a", "control.luau", R"luau(
        assert(systems.register("Sim", "shared_replace", function(dt)
            events.emit("ran", 10)
        end, 0) == true)
        assert(systems.register("Sim", "shared_disable", function(dt)
            events.emit("ran", 20)
        end, 0) == true)
    )luau")
                .has_value());
    REQUIRE(luau.EvalModChunk("mod_b", "control.luau", R"luau(
        assert(systems.replace("shared_replace", function(dt)
            events.emit("ran", 200)
        end) == true)
        assert(systems.disable("shared_disable") == true)
    )luau")
                .has_value());

    world.Tick(1.0 / 60.0);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(200.0));

    // A successful reload of the base owner keeps B's replacement and disable layers live.
    REQUIRE(luau.ReloadMod("mod_a", R"luau(
        assert(systems.register("Sim", "shared_replace", function(dt)
            events.emit("ran", 11)
        end, 0) == true)
        assert(systems.register("Sim", "shared_disable", function(dt)
            events.emit("ran", 21)
        end, 0) == true)
    )luau")
                .has_value());
    ran.clear();
    world.Tick(1.0 / 60.0);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(200.0));

    // A failed reload rolls back the base owner while retaining B's foreign layers.
    auto failed = luau.ReloadMod("mod_a", R"luau(
        assert(systems.register("Sim", "shared_replace", function(dt)
            events.emit("ran", 12)
        end, 0) == true)
        assert(systems.register("Sim", "shared_disable", function(dt)
            events.emit("ran", 22)
        end, 0) == true)
        error("reload failure")
    )luau");
    REQUIRE_FALSE(failed.has_value());
    ran.clear();
    world.Tick(1.0 / 60.0);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(200.0));

    // B detaches without losing A's systems: A's latest good release runs again.
    REQUIRE(luau.ReloadMod("mod_b", "saves.set('b', 'idle')").has_value());
    ran.clear();
    world.Tick(1.0 / 60.0);
    REQUIRE(ran.size() == 2u);
    std::ranges::sort(ran);
    CHECK(ran[0] == doctest::Approx(11.0));
    CHECK(ran[1] == doctest::Approx(21.0));
}

TEST_CASE("luau_system_override: repeat registration updates priority and rejects phase changes") {
    SimWorld world;
    std::vector<f64> order;
    [[maybe_unused]] auto subscription = world.Events().Subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "order"_id) order.push_back(ev.payload);
    });
    world.Scheduler().RegisterSystem(
        SimPhase::Sim, "anchor"_id,
        [&](sim::EntityStore&, f64) { world.Events().Enqueue(LuauNamedEvent{"order"_id, 50.0}); }, 50);

    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("mod_prio", "control.luau", R"luau(
        assert(systems.register("Sim", "moving", function(dt)
            events.emit("order", 100)
        end, 100) == true)
        assert(systems.register("Sim", "moving", function(dt)
            events.emit("order", 10)
        end, 10) == true)
        assert(systems.register("PreSim", "moving", function(dt)
            events.emit("order", 999)
        end, 1) == false)
    )luau")
                .has_value());

    world.Tick(1.0 / 60.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == doctest::Approx(10.0));
    CHECK(order[1] == doctest::Approx(50.0));

    order.clear();
    world.Tick(1.0 / 60.0);
    REQUIRE(order.size() == 2u);
    CHECK(order[0] == doctest::Approx(10.0));
    CHECK(order[1] == doctest::Approx(50.0));
}

TEST_CASE("luau_system_override: lifecycle changes rejected during live callbacks") {
    SimWorld world;
    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("stable", "control.luau", R"luau(
        ui.action { id = "probe", label = "Probe", on_press = function() return "probe" end }
        assert(systems.register("Sim", "stable_sys", function(dt)
            events.emit("stable_ran", 41)
        end, 0) == true)
        rules.add("stable_pipe", "stable_rule", "resolve", 0, function(v, c)
            return v + 1, c
        end)
        events.subscribe("stable_ping", function(payload)
            saves.set("stable_ping", tostring(payload))
        end)
        saves.set("stable_mark", "live")
    )luau")
                .has_value());
    const usize options_before = luau.Options("stable").size();
    REQUIRE(options_before == 1u);

    std::vector<f64> ran;
    [[maybe_unused]] auto subscription = world.Events().Subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "stable_ran"_id) ran.push_back(ev.payload);
    });

    bool scheduler_dispatching = false;
    bool system_reload_rejected = false;
    bool system_reset_rejected = false;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "native_lifecycle_probe"_id, [&](sim::EntityStore&, f64) {
        scheduler_dispatching = world.Scheduler().Dispatching();
        auto reload = luau.ReloadMod("stable", "saves.set('bad_reload', 'system')");
        system_reload_rejected = !reload.has_value();
        luau.Reset();
        system_reset_rejected = luau.Options("stable").size() == options_before;
    });
    world.Tick(1.0 / 60.0);
    REQUIRE(scheduler_dispatching);
    CHECK(system_reload_rejected);
    CHECK(system_reset_rejected);
    CHECK(luau.Options("stable").size() == options_before);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(41.0));

    bool events_dispatching = false;
    bool event_reload_rejected = false;
    bool event_reset_rejected = false;
    const auto probe_id = world.Events().Subscribe<LifecycleProbeEvent>([&](const LifecycleProbeEvent&) {
        events_dispatching = world.Events().Dispatching();
        auto reload = luau.ReloadMod("stable", "saves.set('bad_reload', 'event')");
        event_reload_rejected = !reload.has_value();
        luau.Reset();
        event_reset_rejected = luau.Options("stable").size() == options_before;
    });
    REQUIRE(probe_id != EventQueue::kInvalidSubscription);
    world.Events().Enqueue(LifecycleProbeEvent{});
    world.Events().Flush();
    REQUIRE(events_dispatching);
    CHECK(event_reload_rejected);
    CHECK(event_reset_rejected);
    CHECK(luau.Options("stable").size() == options_before);

    world.Events().Enqueue(LuauNamedEvent{"stable_ping"_id, 7.0});
    world.Events().Flush();
    REQUIRE(luau.EvalModChunk("stable", "check_event", R"luau(
        assert(saves.get("stable_ping") ~= nil)
    )luau")
                .has_value());

    bool rules_dispatching = false;
    bool rule_reload_rejected = false;
    bool rule_reset_rejected = false;
    auto& pipe = world.Rules().GetOrCreate<LuauRuleContext>("lifecycle_probe_pipe"_id);
    pipe.AddRule("native_rule_probe"_id, RuleStage::Resolve, 0, [&](LuauRuleContext&, bool&) {
        rules_dispatching = world.Rules().Dispatching();
        auto reload = luau.ReloadMod("stable", "saves.set('bad_reload', 'rule')");
        rule_reload_rejected = !reload.has_value();
        luau.Reset();
        rule_reset_rejected = luau.Options("stable").size() == options_before;
    });
    LuauRuleContext probe_ctx{};
    REQUIRE(pipe.Execute(probe_ctx));
    REQUIRE(rules_dispatching);
    CHECK(rule_reload_rejected);
    CHECK(rule_reset_rejected);
    CHECK(luau.Options("stable").size() == options_before);

    auto& stable_pipe = world.Rules().GetOrCreate<LuauRuleContext>("stable_pipe"_id);
    LuauRuleContext stable_ctx{5.0, "hit", {}};
    REQUIRE(stable_pipe.Execute(stable_ctx));
    CHECK(stable_ctx.value == doctest::Approx(6.0));

    REQUIRE(luau.EvalModChunk("stable", "check_state", R"luau(
        assert(saves.get("stable_mark") == "live")
        assert(saves.get("bad_reload") == nil)
    )luau")
                .has_value());
}

TEST_CASE("luau_system_override: event handler order survives reload and rollback") {
    SimWorld world;
    std::vector<f64> order;
    [[maybe_unused]] auto subscription = world.Events().Subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "order"_id) order.push_back(ev.payload);
    });
    LuauHost luau{world};

    REQUIRE(luau.EvalModChunk("mod_a", "control.luau", R"luau(
        events.subscribe("tick", function(payload) events.emit("order", 1) end)
        events.subscribe("tick", function(payload) events.emit("order", 2) end)
    )luau")
                .has_value());
    REQUIRE(luau.EvalModChunk("mod_b", "control.luau", R"luau(
        events.subscribe("tick", function(payload) events.emit("order", 3) end)
    )luau")
                .has_value());

    const auto fire = [&] {
        order.clear();
        world.Events().Enqueue(LuauNamedEvent{"tick"_id, 0.0});
        world.Events().Flush();
        world.Events().Flush();
        return order;
    };
    CHECK(fire() == std::vector<f64>{1.0, 2.0, 3.0});

    auto failed = luau.ReloadMod("mod_a", R"luau(
        events.subscribe("tick", function(payload) events.emit("order", 11) end)
        events.subscribe("tick", function(payload) events.emit("order", 12) end)
        error("reload failure")
    )luau");
    REQUIRE_FALSE(failed.has_value());
    CHECK(fire() == std::vector<f64>{1.0, 2.0, 3.0});

    REQUIRE(luau.ReloadMod("mod_a", R"luau(
        events.subscribe("tick", function(payload) events.emit("order", 21) end)
        events.subscribe("tick", function(payload) events.emit("order", 22) end)
    )luau")
                .has_value());
    CHECK(fire() == std::vector<f64>{21.0, 22.0, 3.0});
}

TEST_CASE("luau_system_override: failed reload restores override of dormant system") {
    SimWorld world;
    std::vector<f64> ran;
    [[maybe_unused]] auto subscription = world.Events().Subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "ran"_id) ran.push_back(ev.payload);
    });
    LuauHost luau{world};

    REQUIRE(luau.EvalModChunk("mod_a", "control.luau", R"luau(
        assert(systems.register("Sim", "dormant_target", function(dt)
            events.emit("ran", 1)
        end, 0) == true)
    )luau")
                .has_value());
    REQUIRE(luau.EvalModChunk("mod_b", "control.luau", R"luau(
        assert(systems.replace("dormant_target", function(dt)
            events.emit("ran", 2)
        end) == true)
    )luau")
                .has_value());

    world.Tick(1.0 / 60.0);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(2.0));

    ran.clear();
    REQUIRE(world.Scheduler().UnregisterSystem("dormant_target"_id));
    world.Tick(1.0 / 60.0);
    CHECK(ran.empty());

    auto failed = luau.ReloadMod("mod_b", R"luau(error("reload failure"))luau");
    REQUIRE_FALSE(failed.has_value());

    REQUIRE(world.Scheduler().TryRegisterSystem(
        SimPhase::Sim, "dormant_target"_id, [&](sim::EntityStore&, f64) { ran.push_back(1.0); }, 0));
    world.Tick(1.0 / 60.0);
    REQUIRE(ran.size() == 1u);
    CHECK(ran[0] == doctest::Approx(2.0));
}

} // namespace
