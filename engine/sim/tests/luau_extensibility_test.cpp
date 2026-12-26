#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <cmath>
#include <doctest/doctest.h>
#include <utility>
#include <vector>

namespace {

using namespace sim;
using namespace core::literals;

TEST_CASE("luau_extensibility: data get, ids, and categories expose shallow immutable copies") {
    SimWorld world;
    LuauHost luau{world};

    ModScriptSet mod_a{};
    mod_a.mod_id = "pack_a";
    mod_a.data_luau = R"luau(
        data.extend({
            { type = "weapon", id = "bronze_edge", power = 12, name = "Bronze Edge", sharp = true },
            { type = "weapon", id = "iron_edge", power = 24, name = "Iron Edge", sharp = true },
            { type = "potion", id = "tonic", heal = 50 },
        })
    )luau";

    ModScriptSet mod_b{};
    mod_b.mod_id = "pack_b";
    mod_b.data_updates_luau = R"luau(
        local cats = data.categories()
        assert(#cats == 2 and cats[1] == "potion" and cats[2] == "weapon")

        local ids = data.ids("weapon")
        assert(#ids == 2 and ids[1] == "bronze_edge" and ids[2] == "iron_edge")
        assert(#data.ids("missing") == 0)

        local w = data.get("weapon", "bronze_edge")
        assert(w ~= nil)
        assert(w.type == "weapon" and w.id == "bronze_edge")
        assert(w.power == 12 and w.name == "Bronze Edge" and w.sharp == true)
        assert(data.get("weapon", "nonexistent") == nil)

        -- Mutating the returned copy must not affect the stored prototype.
        w.power = 9999
        local again = data.get("weapon", "bronze_edge")
        assert(again ~= nil and again.power == 12)

        assert(data.patch("weapon", "bronze_edge", { power = w.power + 0 - 9999 + 30 }) == true)
    )luau";
    mod_b.data_final_fixes_luau = R"luau(
        local w = data.get("weapon", "bronze_edge")
        assert(w ~= nil and w.power == 30)
    )luau";

    const std::vector<ModScriptSet> ordered{mod_a, mod_b};
    auto res = luau.RunStage1Data(ordered);
    REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().message.c_str()));
    const auto* w = luau.Prototypes().find("weapon", "bronze_edge");
    REQUIRE(w != nullptr);
    CHECK(w->numbers.at("power") == doctest::Approx(30.0));
}

TEST_CASE("luau_extensibility: systems wrap, set_priority, has, and reload rollback") {
    SimWorld world;
    std::vector<Str> trace;
    world.Scheduler().RegisterSystem(
        SimPhase::Sim, "core_step"_id,
        [&](sim::EntityStore&, f64 dt) { trace.push_back("core:" + std::to_string(static_cast<i32>(dt * 100.0))); },
        50);
    world.Scheduler().RegisterSystem(
        SimPhase::Sim, "late_step"_id, [&](sim::EntityStore&, f64) { trace.emplace_back("late"); }, 100);

    {
        LuauHost luau{world};
        luau.RegisterHostFunction("probe", "mark",
                                  [&](StrView, Span<const LuauScalar> args) -> Expected<std::vector<LuauScalar>, Str> {
                                      if (!args.empty()) {
                                          if (const auto* s = std::get_if<Str>(args.data())) trace.push_back(*s);
                                      }
                                      return std::vector<LuauScalar>{};
                                  });

        REQUIRE(luau.EvalModChunk("wrap_a", "control.luau", R"luau(
            assert(systems.has("core_step") == true)
            assert(systems.has("no_such_system") == false)
            assert(systems.wrap("no_such_system", function(dt, next_fn) next_fn() end) == false)

            local saved_next = nil
            assert(systems.wrap("core_step", function(dt, next_fn)
                saved_next = next_fn
                probe.mark("a_before")
                next_fn(dt * 2.0)
                probe.mark("a_after")
            end) == true)

            assert(systems.set_priority("late_step", 10) == true)
            assert(systems.set_priority("missing", 10) == false)
        )luau")
                    .has_value());

        world.Tick(0.1);
        REQUIRE(trace.size() == 4u);
        CHECK(trace[0] == "late");
        CHECK(trace[1] == "a_before");
        CHECK(trace[2] == "core:20");
        CHECK(trace[3] == "a_after");

        // Second mod wraps outermost around wrap_a.
        REQUIRE(luau.EvalModChunk("wrap_b", "control.luau", R"luau(
            assert(systems.wrap("core_step", function(dt, next_fn)
                probe.mark("b_before")
                next_fn()
                probe.mark("b_after")
            end) == true)
        )luau")
                    .has_value());

        trace.clear();
        world.Tick(0.1);
        REQUIRE(trace.size() == 6u);
        CHECK(trace[0] == "late");
        CHECK(trace[1] == "b_before");
        CHECK(trace[2] == "a_before");
        CHECK(trace[3] == "core:20");
        CHECK(trace[4] == "a_after");
        CHECK(trace[5] == "b_after");

        // Failed reload rolls back cleanly without losing wrap_a.
        auto failed = luau.ReloadMod("wrap_a", R"luau(
            systems.wrap("core_step", function(dt, next_fn)
                probe.mark("broken")
                next_fn()
            end)
            error("boom")
        )luau");
        CHECK_FALSE(failed.has_value());

        trace.clear();
        world.Tick(0.1);
        REQUIRE(trace.size() == 6u);
        CHECK(trace[2] == "a_before");

        // Successful reload without wrap detaches wrap_a cleanly.
        REQUIRE(luau.ReloadMod("wrap_a", "saves.set('idle', '1')").has_value());
        trace.clear();
        world.Tick(0.1);
        REQUIRE(trace.size() == 4u);
        CHECK(trace[1] == "b_before");
        CHECK(trace[2] == "core:10");
        CHECK(trace[3] == "b_after");
    }

    // After LuauHost teardown, the trampoline remains safe and invokes the base C++ system directly.
    trace.clear();
    world.Tick(0.1);
    REQUIRE(trace.size() == 2u);
    CHECK(trace[1] == "core:10");
}

TEST_CASE("luau_extensibility: systems wrap rejects expired next callback") {
    SimWorld world;
    u32 runs = 0;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "target"_id, [&](sim::EntityStore&, f64) { ++runs; });

    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("expire_mod", "control.luau", R"luau(
        local captured = nil
        assert(systems.wrap("target", function(dt, next_fn)
            captured = next_fn
            next_fn()
        end) == true)
        events.subscribe("try_stale", function()
            local ok = pcall(function() captured() end)
            assert(not ok, "stale next_fn must fail")
            saves.set("expired_blocked", "yes")
        end)
    )luau")
                .has_value());

    world.Tick(1.0 / 60.0);
    CHECK(runs == 1u);
    world.Events().Enqueue(LuauNamedEvent{"try_stale"_id, 0.0});
    world.Events().Flush();
    CHECK(runs == 1u);
    REQUIRE(luau.EvalModChunk("expire_mod", "verify", "assert(saves.get('expired_blocked') == 'yes')").has_value());
}

TEST_CASE("luau_extensibility: rules remove and execute create custom pipelines on demand") {
    SimWorld world;
    auto& base_pipe = world.Rules().GetOrCreate<LuauRuleContext>("shared_formula"_id);
    base_pipe.AddRule("native_base"_id, RuleStage::Resolve, 0, [](LuauRuleContext& ctx, bool&) { ctx.value *= 2.0; });

    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("mod_a", "control.luau", R"luau(
        rules.add("shared_formula", "bonus", "before", 5, function(val, cancelled)
            return val + (rules.param("flat") or 0), cancelled
        end)
        local out, cancelled = rules.execute("shared_formula", 10, "hit", { flat = 5 })
        assert(out == 30 and cancelled == false)

        -- Custom DLC pipeline created on demand by rules.execute.
        local empty_val, empty_cancel = rules.execute("custom_dlc_pipe", 42, "init")
        assert(empty_val == 42 and empty_cancel == false)

        rules.add("custom_dlc_pipe", "scale", "resolve", 1, function(val, c)
            if rules.tag() == "boost" then
                return val * (rules.param("mult") or 1), c
            end
            return val, true
        end)
        local boosted, b_cancel = rules.execute("custom_dlc_pipe", 10, "boost", { mult = 4 })
        assert(boosted == 40 and b_cancel == false)
        local stopped, s_cancel = rules.execute("custom_dlc_pipe", 10, "halt")
        assert(stopped == 10 and s_cancel == true)

        assert(rules.remove("shared_formula", "native_base") == false)
        assert(rules.remove("shared_formula", "bonus") == true)
        assert(rules.remove("shared_formula", "bonus") == false)

        local after_rm, rm_cancel = rules.execute("shared_formula", 10, "hit", { flat = 5 })
        assert(after_rm == 20 and rm_cancel == false)
    )luau")
                .has_value());
    CHECK(world.Rules().find<LuauRuleContext>("custom_dlc_pipe"_id) != nullptr);
    CHECK(base_pipe.size() == 1u);
}

TEST_CASE("luau_extensibility: structured events emit, trigger, DispatchEvent, and SetScriptEventHook") {
    SimWorld world;
    LuauHost luau{world};

    std::vector<std::pair<StrID, bool>> observed;
    i64 observed_amount = 0;
    luau.SetScriptEventHook([&](StrID name, Span<const std::pair<Str, LuauScalar>> fields, bool immediate) {
        observed.emplace_back(name, immediate);
        for (const auto& [k, v] : fields) {
            if (k == "amount") {
                if (const auto* n = std::get_if<f64>(&v)) observed_amount = static_cast<i64>(*n);
            }
        }
    });

    REQUIRE(luau.EvalModChunk("ev_a", "control.luau", R"luau(
        events.subscribe("hit", function(ev)
            if type(ev) == "table" then
                -- Mutate local copy to verify subscriber isolation.
                ev.mutated = true
                saves.set("last_kind", tostring(ev.kind) .. ":" .. tostring(ev.amount) .. ":" .. tostring(ev.crit))
            else
                saves.set("last_num", tostring(ev))
            end
        end)
    )luau")
                .has_value());
    REQUIRE(luau.EvalModChunk("ev_b", "control.luau", R"luau(
        events.subscribe("hit", function(ev)
            if type(ev) == "table" then
                assert(ev.mutated == nil, "each subscriber must receive an isolated table copy")
                saves.set("b_amount", tostring(ev.amount))
            end
        end)
    )luau")
                .has_value());

    // C++ DispatchEvent must NOT invoke SetScriptEventHook (prevents echo loops).
    const std::pair<StrView, LuauScalar> cpp_fields[]{
        {"kind", Str{"slash"}},
        {"amount", 77.0},
        {"crit", true},
    };
    luau.DispatchEvent("hit"_id, cpp_fields);
    CHECK(observed.empty());
    REQUIRE(luau.EvalModChunk("ev_a", "chk1", "assert(saves.get('last_kind') == 'slash:77:true')").has_value());
    REQUIRE(luau.EvalModChunk("ev_b", "chk1", "assert(saves.get('b_amount') == '77')").has_value());

    // Immediate synchronous dispatch via events.trigger.
    REQUIRE(luau.EvalModChunk("ev_a", "trig", R"luau(
        events.trigger("hit", { kind = "fire", amount = 123, crit = false })
        assert(saves.get("last_kind") == "fire:123:false")
    )luau")
                .has_value());
    REQUIRE(observed.size() == 1u);
    CHECK(observed[0].first == "hit"_id);
    CHECK(observed[0].second == true);
    CHECK(observed_amount == 123);

    // Deferred dispatch via events.emit only fires on Flush.
    observed.clear();
    REQUIRE(luau.EvalModChunk("ev_a", "defer", R"luau(
        events.emit("hit", { kind = "ice", amount = 55, crit = true })
        assert(saves.get("last_kind") == "fire:123:false")
    )luau")
                .has_value());
    CHECK(observed.empty());
    world.Events().Flush();
    REQUIRE(observed.size() == 1u);
    CHECK(observed[0].first == "hit"_id);
    CHECK(observed[0].second == false);
    CHECK(observed_amount == 55);
    REQUIRE(luau.EvalModChunk("ev_a", "chk2", "assert(saves.get('last_kind') == 'ice:55:true')").has_value());
}

TEST_CASE("luau_extensibility: ecs has_component, remove_component, query, and RegisterHostFunction") {
    SimWorld world;
    LuauHost luau{world};

    luau.RegisterHostFunction(
        "mathx", "add_and_tag",
        [](StrView mod_id, Span<const LuauScalar> args) -> Expected<std::vector<LuauScalar>, Str> {
            if (args.size() < 2) return std::unexpected(Str{"need two numbers"});
            const auto* a = std::get_if<f64>(args.data());
            const auto* b = std::get_if<f64>(&args[1]);
            if (!a || !b) return std::unexpected(Str{"args must be numbers"});
            return std::vector<LuauScalar>{*a + *b, Str(mod_id)};
        });

    REQUIRE(luau.EvalModChunk("ecs_mod", "control.luau", R"luau(
        assert(ecs.define_component("TagBadge", { rank = "i32" }) == true)
        local e1 = ecs.create()
        local e2 = ecs.create()
        assert(ecs.has_component(e1, "TagBadge") == false)
        assert(ecs.set_component(e1, "TagBadge", { rank = 1 }) == true)
        assert(ecs.set_component(e2, "TagBadge", { rank = 2 }) == true)
        assert(ecs.has_component(e1, "TagBadge") == true)

        local found = ecs.query("TagBadge")
        assert(#found == 2)

        assert(ecs.remove_component(e1, "TagBadge") == true)
        assert(ecs.remove_component(e1, "TagBadge") == false)
        assert(ecs.has_component(e1, "TagBadge") == false)
        assert(#ecs.query("TagBadge") == 1)

        local sum, owner = mathx.add_and_tag(19, 23)
        assert(sum == 42 and owner == "ecs_mod")

        local ok_err = pcall(function() mathx.add_and_tag(1) end)
        assert(not ok_err)

        -- Host table is read-only inside the sandbox.
        local ok_ro = pcall(function() mathx.add_and_tag = nil end)
        assert(not ok_ro)
    )luau")
                .has_value());

    // Host functions survive Reset().
    luau.Reset();
    REQUIRE(luau.EvalModChunk("after_reset", "chk", R"luau(
        local sum, owner = mathx.add_and_tag(2, 5)
        assert(sum == 7 and owner == "after_reset")
    )luau")
                .has_value());

    // Unregistering with an empty LuauHostFn removes the binding.
    luau.RegisterHostFunction("mathx", "add_and_tag", {});
    CHECK_FALSE(luau.EvalModChunk("after_rm", "chk", "return mathx.add_and_tag(1, 2)").has_value());
}

TEST_CASE("luau_extensibility: EmitScriptDocsMarkdown renders reflected schemas and sandbox APIs") {
    SimWorld world;
    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("doc_mod", "control.luau", R"luau(
        assert(ecs.define_component("HeroStats", { hp = "i64", speed = "f32" }) == true)
    )luau")
                .has_value());

    const Str md = LuauHost::EmitScriptDocsMarkdown(world, "Test SDK");
    CHECK(md.find("# Test SDK scripting reference") != Str::npos);
    CHECK(md.find("## Sandbox globals") != Str::npos);
    CHECK(md.find("### `HeroStats`") != Str::npos);
    CHECK(md.find("| `hp` | `number` |") != Str::npos);
    CHECK(md.find("| `speed` | `number` |") != Str::npos);
}

} // namespace
