#include <engine/sim/luau_host.hpp>

#include <chrono>
#include <cmath>
#include <doctest/doctest.h>
#include <iostream>
#include <vector>

namespace {

using namespace engine::sim;
using namespace engine::core::literals;
using Clock = std::chrono::steady_clock;

TEST_CASE("luau_mod_test: test_two_stage_mod_loader_bridge_and_hot_reload") {
    SimWorld world;

    // Register a C++ system that the Luau mod will replace, and a C++ system it will disable.
    u32 cpp_disabled_runs = 0;
    u32 cpp_replaced_runs = 0;
    world.scheduler().register_system(SimPhase::Sim, "cpp_to_disable"_id,
                                      [&](entt::registry&, f64) { ++cpp_disabled_runs; });
    world.scheduler().register_system(SimPhase::Sim, "cpp_to_replace"_id,
                                      [&](entt::registry&, f64) { ++cpp_replaced_runs; });

    // Register a baseline C++ rule on RulePipeline<LuauRuleContext>
    auto& damage_pipe = world.rules().get_or_create<LuauRuleContext>("damage_formula"_id);
    damage_pipe.add_rule("cpp_base"_id, RuleStage::Resolve, 10, [](LuauRuleContext& ctx, bool&) { ctx.value *= 2.0; });

    LuauHost luau{world};

    // Factorio Two-Stage Loader: 2 mods in topological order adding 300 prototypes (>256!)
    ModScriptSet base_mod{};
    base_mod.mod_id = "base_pack";
    base_mod.data_luau = R"luau(
        local batch = {}
        for i = 1, 200 do
            table.insert(batch, { type = "item", id = "item_" .. tostring(i), power = i * 5 })
        end
        data.extend(batch)
    )luau";

    ModScriptSet expansion_mod{};
    expansion_mod.mod_id = "expansion_mod";
    expansion_mod.data_luau = R"luau(
        local batch = {}
        for i = 201, 300 do
            table.insert(batch, { type = "item", id = "item_" .. tostring(i), power = i * 5 })
        end
        data.extend(batch)
    )luau";
    expansion_mod.data_updates_luau = R"luau(
        data.patch("item", "item_1", { power = 999 })
    )luau";
    expansion_mod.data_final_fixes_luau = R"luau(
        data.patch("item", "item_1", { finalized = true })
    )luau";
    expansion_mod.control_luau = R"luau(
        -- 1. Disable and replace C++ systems
        assert(systems.disable("cpp_to_disable") == true)
        assert(systems.replace("cpp_to_replace", function(dt)
            saves.set("last_dt", tostring(dt))
            saves.set("ticks", tostring((tonumber(saves.get("ticks")) or 0) + 1))
        end) == true)

        -- 2. Define custom runtime component in DynamicPodStorage + native Luau vector & buffer
        assert(ecs.define_component("ModAura", { power = "f64", stacks = "i32" }) == true)
        local hero = ecs.create()
        local weapon = ecs.create()
        ecs.set_transform(hero, vector.create(3, 4, 5))
        local pos = ecs.get_transform(hero)
        assert(pos.x == 3 and pos.y == 4 and pos.z == 5)

        local buf = buffer.create(8)
        buffer.writei32(buf, 0, 1337)
        assert(buffer.readi32(buf, 0) == 1337)

        assert(ecs.set_component(hero, "ModAura", { power = 42.5, stacks = 3 }) == true)
        local aura = ecs.get_component(hero, "ModAura")
        assert(aura ~= nil and aura.power == 42.5 and aura.stacks == 3)

        -- 3. Relationship in RelationStore
        ecs.set_relation(hero, "EquippedIn", weapon, "main_hand")
        assert(ecs.get_relation(hero, "EquippedIn", "main_hand") == weapon)

        -- 4. Override RulePipeline formula (Before stage adds +25 before C++ *2)
        rules.add("damage_formula", "mod_bonus", "before", 5, function(val, cancelled)
            return val + 25, cancelled
        end)

        -- 5. Persist isolated mod save data
        saves.set("quest_stage", "chapter_2")
    )luau";

    const std::vector<ModScriptSet> ordered{base_mod, expansion_mod};
    auto s1 = luau.run_stage1_data(ordered);
    REQUIRE_MESSAGE(s1.has_value(), (s1 ? "" : s1.error().message.c_str()));

    // Verify >256 prototypes (300 total) + data-updates + data-final-fixes patches!
    REQUIRE_MESSAGE(luau.prototypes().count("item") == 300u, "expected 300 item prototypes");
    const PrototypeRecord* item1 = luau.prototypes().find("item", "item_1");
    REQUIRE_MESSAGE((item1 != nullptr && item1->numbers.at("power") == 999.0 && item1->flags.at("finalized")),
                    "Stage 1 data-updates/data-final-fixes patch mismatch");

    auto s2 = luau.run_stage2_control(ordered);
    REQUIRE_MESSAGE(s2.has_value(), (s2 ? "" : s2.error().message.c_str()));

    // Tick world: disabled & replaced C++ systems must NOT run!
    world.tick(1.0 / 60.0);
    REQUIRE_MESSAGE(cpp_disabled_runs == 0u, "disabled C++ system still ran");
    REQUIRE_MESSAGE(cpp_replaced_runs == 0u, "replaced C++ system still ran");

    // Execute shared RulePipeline: (100 + 25) * 2 = 250
    LuauRuleContext rctx{100.0, "slash", {}};
    REQUIRE_MESSAGE(damage_pipe.execute(rctx), "damage_formula rule pipeline should not cancel");
    REQUIRE_MESSAGE(std::abs(rctx.value - 250.0) < 1e-6, "Luau RulePipeline override value mismatch");

    // Verify saves.mods["expansion_mod"] persisted in SimWorld::mod_saves()
    REQUIRE_MESSAGE(world.mod_saves().get("expansion_mod").has_value(), "saves.mods[expansion_mod] not persisted");

    // Live Luau hot-reload (< 5 ms!) preserving saves.mods[mod_id] and updating rule formula
    const Str control_v2 = R"luau(
        assert(saves.get("quest_stage") == "chapter_2")
        assert(saves.get("ticks") == "1")
        saves.set("reloaded", "yes")
        rules.add("damage_formula", "mod_bonus", "before", 5, function(val, cancelled)
            return val + 50, cancelled
        end)
    )luau";

    const auto t0 = Clock::now();
    auto reload_res = luau.reload_mod("expansion_mod", control_v2);
    const auto t1 = Clock::now();
    REQUIRE_MESSAGE(reload_res.has_value(), (reload_res ? "" : reload_res.error().message.c_str()));

    const f64 reload_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();
    std::cout << "luau_hot_reload_ms=" << reload_ms << "\n";
    REQUIRE_MESSAGE(reload_ms < 5.0, "Luau mod hot reload exceeded 5 ms target");

    // Verify updated rule formula: (100 + 50) * 2 = 300
    LuauRuleContext rctx2{100.0, "slash", {}};
    REQUIRE_MESSAGE(damage_pipe.execute(rctx2), "reloaded damage_formula cancelled unexpectedly");
    REQUIRE_MESSAGE(std::abs(rctx2.value - 300.0) < 1e-6, "reloaded Luau RulePipeline formula mismatch");

    // Verify .d.luau emitter output parses cleanly with Luau's strict Ast parser!
    const Str dts = LuauHost::emit_dts(world, "Core SDK");
    REQUIRE_MESSAGE(dts.contains("export type ModAura = {"), "generated .d.luau missing ModAura schema");
    auto parse_res = LuauHost::validate_luau_syntax(dts);
    REQUIRE_MESSAGE(parse_res.has_value(), (parse_res ? "" : parse_res.error().message.c_str()));
}

TEST_CASE("luau_mod_test: test_sandbox_escapes_and_quotas_blocked") {
    SimWorld world;
    LuauHost luau{world, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};

    // 1. Blocked globals: os, io, loadfile, dofile
    auto r_globals = luau.eval_mod_chunk("untrusted", "globals_check", R"luau(
        assert(os == nil, "os must be nil")
        assert(io == nil, "io must be nil")
        assert(loadfile == nil, "loadfile must be nil")
        assert(dofile == nil, "dofile must be nil")
    )luau");
    REQUIRE_MESSAGE(r_globals.has_value(), (r_globals ? "" : r_globals.error().message.c_str()));

    // 2. Path traversal via require blocked
    auto r_trav = luau.eval_mod_chunk("untrusted", "traversal", R"luau(
        require("../../etc/passwd")
    )luau");
    REQUIRE_MESSAGE(!r_trav.has_value(), "path traversal require must fail");

    // 3. Infinite loop quota exhaustion cleanly interrupted without crashing host
    auto r_inf = luau.eval_mod_chunk("untrusted", "infinite_loop", R"luau(
        local x = 0
        while true do
            x += 1
        end
    )luau");
    REQUIRE_MESSAGE(!r_inf.has_value(), "infinite loop must be terminated by instruction quota");
    REQUIRE_MESSAGE(r_inf.error().message.contains("quota"), "expected quota error message");

    // 4. Host remains healthy and responsive after blocked sandbox attempt
    auto r_after = luau.eval_mod_chunk("trusted", "after_check", R"luau(
        local a = 2 + 2
        assert(a == 4)
    )luau");
    REQUIRE_MESSAGE(r_after.has_value(), "host unhealthy after quota interruption");
}

TEST_CASE("luau_mod_test: security_kv_overflow_teardown_uaf_and_stale_entity") {
    SimWorld world;

    // 1. Crafted overflow/truncated KV blob in mod_saves must not crash or loop
    const Str bad_blob = "999999999999999999999999:abc\n3:key100:short";
    world.mod_saves().set("evil_mod", ByteSpan{reinterpret_cast<const byte*>(bad_blob.data()), bad_blob.size()});

    // 2. Register event handler, rule, and system inside scoped LuauHost, then destroy LuauHost
    {
        LuauHost host(world);
        REQUIRE(host.eval_mod_chunk("evil_mod", "evil.luau",
                                    "events.subscribe('ping', function(x) return x end)\n"
                                    "rules.add('dmg', 'r1', 'resolve', 1, function(v, c) return v + 1, c end)\n"
                                    "local e = ecs.create()\n"
                                    "ecs.destroy(e)\n"
                                    "local t = ecs.get_transform(e)\n"
                                    "assert(t == nil)\n"
                                    "ecs.define_component('TmpComp', { hp = 'i32' })\n"
                                    "assert(ecs.set_component(e, 'TmpComp', { hp = 42 }) == false)\n"
                                    "assert(ecs.get_component(e, 'TmpComp') == nil)\n")
                    .has_value());
    }

    // 3. After LuauHost destruction, ticking world & firing events must be 100% UAF-free under ASan!
    world.events().enqueue(LuauNamedEvent{"ping"_id, 123.0});
    world.tick(1.0 / 60.0);
    LuauRuleContext ctx{10.0, "test", {}};
    (void)world.rules().get_or_create<LuauRuleContext>("dmg"_id).execute(ctx);
    CHECK(ctx.value == doctest::Approx(10.0));
}

TEST_CASE("luau_mod_test: controls use per-mod callbacks and reload safely") {
    SimWorld world;
    LuauHost luau{world};
    const StrView source = R"luau(
        ui.toggle { id = "enabled", label = "Enabled", default = true,
                    on_change = function(v) saves.set("enabled", tostring(v)) end }
        ui.submenu { id = "page", label = "Details", visible_when = "enabled" }
        ui.section { id = "section", label = "More", parent = "page" }
        ui.choice { id = "color", label = "Color", choices = { "Amber", "Blue" }, parent = "section" }
        ui.int { id = "count", label = "Count", min = -5, max = 10, step = 3 }
        ui.slider { id = "scale", label = "Scale" }
        ui.action { id = "check", label = "Check", on_press = function()
            return saves.get("enabled") or "unknown"
        end }
    )luau";
    REQUIRE(luau.eval_mod_chunk("alpha", "ui", source).has_value());
    REQUIRE(luau.eval_mod_chunk("beta", "ui", source).has_value());
    const auto rows = luau.options("alpha");
    REQUIRE(rows.size() == 7);
    CHECK(rows.front().initial == 1);
    CHECK(rows[1].visible_when == "enabled");
    CHECK(rows[3].parent == "section");
    CHECK(rows[3].choices.back() == "Blue");
    CHECK_FALSE(luau.activate_option("alpha", "color", 0).has_value());
    CHECK(luau.activate_option("alpha", "enabled", 1).has_value());
    const auto saved = world.mod_saves();
    CHECK(luau.activate_option("alpha", "enabled", 0).has_value());
    CHECK(luau.activate_option("alpha", "check").value_or("") == "false");
    CHECK(luau.activate_option("beta", "check").value_or("") == "unknown");
    world.mod_saves() = saved;
    luau.restore_mod_saves();
    CHECK(luau.activate_option("alpha", "check").value_or("") == "true");
    CHECK_FALSE(luau.reload_mod("alpha", "ui.action {").has_value());
    CHECK(luau.activate_option("alpha", "check").value_or("") == "true");
    REQUIRE(luau.reload_mod("alpha", R"luau(
        ui.action { id = "check", label = "Check", on_press = function() return "reloaded" end }
    )luau")
                .has_value());
    CHECK(luau.options("alpha").size() == 1);
    CHECK_FALSE(luau.activate_option("alpha", "enabled", 0).has_value());
    CHECK(luau.activate_option("alpha", "check").value_or("") == "reloaded");
    CHECK_FALSE(luau.eval_mod_chunk("alpha", "duplicate", source).has_value());
    CHECK_FALSE(luau.eval_mod_chunk("invalid", "parent", "ui.section{id='x',label='Test',parent='x'}").has_value());
    CHECK_FALSE(luau.eval_mod_chunk("invalid", "number", "ui.slider{id='x',label='Test',min=0/0}").has_value());
    CHECK(luau.options("invalid").empty());
}

} // namespace
