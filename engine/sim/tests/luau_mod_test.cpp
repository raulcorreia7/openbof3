#include <engine/sim/luau_host.hpp>

#include <chrono>
#include <cmath>
#include <doctest/doctest.h>
#include <iostream>
#include <memory>
#include <vector>

namespace {

using namespace sim;
using namespace core::literals;
using Clock = std::chrono::steady_clock;

TEST_CASE("luau_mod_test: test_two_stage_mod_loader_bridge_and_hot_reload") {
    SimWorld world;

    // Register a C++ system that the Luau mod will replace, and a C++ system it will disable.
    u32 cpp_disabled_runs = 0;
    u32 cpp_replaced_runs = 0;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "cpp_to_disable"_id,
                                     [&](entt::registry&, f64) { ++cpp_disabled_runs; });
    world.Scheduler().RegisterSystem(SimPhase::Sim, "cpp_to_replace"_id,
                                     [&](entt::registry&, f64) { ++cpp_replaced_runs; });

    // Register a baseline C++ rule on RulePipeline<LuauRuleContext>
    auto& damage_pipe = world.Rules().GetOrCreate<LuauRuleContext>("damage_formula"_id);
    damage_pipe.AddRule("cpp_base"_id, RuleStage::Resolve, 10, [](LuauRuleContext& ctx, bool&) { ctx.value *= 2.0; });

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
    auto s1 = luau.RunStage1Data(ordered);
    REQUIRE_MESSAGE(s1.has_value(), (s1 ? "" : s1.error().message.c_str()));

    // Verify >256 prototypes (300 total) + data-updates + data-final-fixes patches!
    REQUIRE_MESSAGE(luau.Prototypes().Count("item") == 300u, "expected 300 item prototypes");
    const PrototypeRecord* item1 = luau.Prototypes().find("item", "item_1");
    REQUIRE_MESSAGE((item1 != nullptr && item1->numbers.at("power") == 999.0 && item1->flags.at("finalized")),
                    "Stage 1 data-updates/data-final-fixes patch mismatch");

    auto s2 = luau.RunStage2Control(ordered);
    REQUIRE_MESSAGE(s2.has_value(), (s2 ? "" : s2.error().message.c_str()));

    // Tick world: disabled & replaced C++ systems must NOT run!
    world.Tick(1.0 / 60.0);
    REQUIRE_MESSAGE(cpp_disabled_runs == 0u, "disabled C++ system still ran");
    REQUIRE_MESSAGE(cpp_replaced_runs == 0u, "replaced C++ system still ran");

    // Execute shared RulePipeline: (100 + 25) * 2 = 250
    LuauRuleContext rctx{100.0, "slash", {}};
    REQUIRE_MESSAGE(damage_pipe.Execute(rctx), "damage_formula rule pipeline should not cancel");
    REQUIRE_MESSAGE(std::abs(rctx.value - 250.0) < 1e-6, "Luau RulePipeline override value mismatch");

    // Verify saves.mods["expansion_mod"] persisted in SimWorld::mod_saves()
    REQUIRE_MESSAGE(world.ModSaves().get("expansion_mod").has_value(), "saves.mods[expansion_mod] not persisted");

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
    auto reload_res = luau.ReloadMod("expansion_mod", control_v2);
    const auto t1 = Clock::now();
    REQUIRE_MESSAGE(reload_res.has_value(), (reload_res ? "" : reload_res.error().message.c_str()));

    const f64 reload_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();
    std::cout << "luau_hot_reload_ms=" << reload_ms << "\n";
#if defined(__has_feature)
  #define OPENBOF_HAS_ASAN __has_feature(address_sanitizer)
#else
  #define OPENBOF_HAS_ASAN 0
#endif
#if defined(__SANITIZE_ADDRESS__) || OPENBOF_HAS_ASAN || !defined(NDEBUG)
    constexpr f64 kMaxReloadMs = 100.0;
#else
    constexpr f64 kMaxReloadMs = 5.0;
#endif
#undef OPENBOF_HAS_ASAN
    REQUIRE_MESSAGE(reload_ms < kMaxReloadMs, "Luau mod hot reload exceeded target budget");

    // Verify updated rule formula: (100 + 50) * 2 = 300
    LuauRuleContext rctx2{100.0, "slash", {}};
    REQUIRE_MESSAGE(damage_pipe.Execute(rctx2), "reloaded damage_formula cancelled unexpectedly");
    REQUIRE_MESSAGE(std::abs(rctx2.value - 300.0) < 1e-6, "reloaded Luau RulePipeline formula mismatch");

    // Verify .d.luau emitter output parses cleanly with Luau's strict Ast parser!
    const Str dts = LuauHost::EmitDts(world, "Core SDK");
    REQUIRE_MESSAGE(dts.contains("export type ModAura = {"), "generated .d.luau missing ModAura schema");
    auto parse_res = LuauHost::ValidateLuauSyntax(dts);
    REQUIRE_MESSAGE(parse_res.has_value(), (parse_res ? "" : parse_res.error().message.c_str()));
}

TEST_CASE("luau_mod_test: test_sandbox_escapes_and_quotas_blocked") {
    SimWorld world;
    LuauHost luau{world, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};

    // 1. Blocked globals: os, io, loadfile, dofile
    auto r_globals = luau.EvalModChunk("untrusted", "globals_check", R"luau(
        assert(os == nil, "os must be nil")
        assert(io == nil, "io must be nil")
        assert(loadfile == nil, "loadfile must be nil")
        assert(dofile == nil, "dofile must be nil")
    )luau");
    REQUIRE_MESSAGE(r_globals.has_value(), (r_globals ? "" : r_globals.error().message.c_str()));

    // 2. Path traversal via require blocked
    auto r_trav = luau.EvalModChunk("untrusted", "traversal", R"luau(
        require("../../etc/passwd")
    )luau");
    REQUIRE_MESSAGE(!r_trav.has_value(), "path traversal require must fail");

    // 3. Infinite loop quota exhaustion cleanly interrupted without crashing host
    auto r_inf = luau.EvalModChunk("untrusted", "infinite_loop", R"luau(
        local x = 0
        while true do
            x += 1
        end
    )luau");
    REQUIRE_MESSAGE(!r_inf.has_value(), "infinite loop must be terminated by instruction quota");
    REQUIRE_MESSAGE(r_inf.error().message.contains("quota"), "expected quota error message");

    // 4. Host remains healthy and responsive after blocked sandbox attempt
    auto r_after = luau.EvalModChunk("trusted", "after_check", R"luau(
        local a = 2 + 2
        assert(a == 4)
    )luau");
    REQUIRE_MESSAGE(r_after.has_value(), "host unhealthy after quota interruption");
}

TEST_CASE("Data phases publish only validated records into the live simulator") {
    SimWorld world;
    LuauHost luau{world};
    ModScriptSet mod;
    mod.mod_id = "isolated";
    mod.data_luau = R"luau(
        data.extend({{ type = "item", id = "spear", cost = 2 }})
        ecs.create()
        saves.set("stage", "data")
        rules.add("data_only", "preview", "resolve", 1, function(v, c) return v, c end)
    )luau";
    mod.data_updates_luau = "data.patch('item', 'spear', {cost = 3})";
    mod.data_final_fixes_luau = "error('cancel')";
    const auto scripts = std::span(&mod, 1);
    CHECK_FALSE(luau.RunStage1Data(scripts));
    CHECK_FALSE(luau.Prototypes().find("item", "spear"));
    CHECK(world.Registry().storage<entt::entity>().free_list() == 0);
    CHECK_FALSE(world.ModSaves().get("isolated"));
    CHECK_FALSE(world.Rules().find<LuauRuleContext>("data_only"_id));
    mod.data_final_fixes_luau.clear();
    REQUIRE(luau.RunStage1Data(scripts));
    const auto* spear = luau.Prototypes().find("item", "spear");
    REQUIRE(spear);
    CHECK(spear->numbers.at("cost") == 3);
    CHECK(world.Registry().storage<entt::entity>().free_list() == 0);
    CHECK_FALSE(world.ModSaves().get("isolated"));
    CHECK_FALSE(world.Rules().find<LuauRuleContext>("data_only"_id));
}

TEST_CASE("Luau saves use binary strings, a stable key order and complete records") {
    SimWorld world;
    LuauHost luau{world};
    constexpr StrView kWrite = R"luau(
        saves.set("z", "last")
        saves.set("a\000key", "x\000y")
        saves.set("a", "first")
        assert(saves.get("a\000key") == "x\000y")
        assert(saves.get("a") == "first")
    )luau";
    REQUIRE(luau.EvalModChunk("binary", "write", kWrite).has_value());
    const auto saved = world.ModSaves().get("binary");
    REQUIRE(saved);
    const char expected[] = "1:a5:first\n5:a\0key3:x\0y\n1:z4:last\n";
    CHECK(std::ranges::equal(*saved, std::as_bytes(std::span(expected, sizeof(expected) - 1))));
    const auto revision = luau.SaveRevision();
    REQUIRE(luau.ReloadMod("binary", kWrite).has_value());
    CHECK(luau.SaveRevision() == revision);
    for (const StrView tail : {"10:truncated", "18446744073709551616:overflow", "1:a3:bad\n", "1:b2:x"}) {
        const Str input = "1:a5:first\n" + Str(tail);
        const auto bytes = std::as_bytes(std::span(input));
        world.ModSaves().Set("binary", bytes);
        luau.RestoreModSaves();
        CHECK(luau.EvalModChunk("binary", "read", "assert(saves.get('a') == nil)").has_value());
        CHECK_FALSE(luau.EvalModChunk("binary", "write", "saves.set('a', 'other')").has_value());
        luau.PersistModSaves();
        CHECK(std::ranges::equal(*world.ModSaves().get("binary"), bytes));
    }
}

TEST_CASE("luau_mod_test: security_kv_overflow_teardown_uaf_and_stale_entity") {
    SimWorld world;

    // 1. Crafted overflow/truncated KV blob in mod_saves must not crash or loop
    const Str bad_blob = "999999999999999999999999:abc\n3:key100:short";
    world.ModSaves().Set("evil_mod", ByteSpan{reinterpret_cast<const byte*>(bad_blob.data()), bad_blob.size()});

    // 2. Register event handler, rule, and system inside scoped LuauHost, then destroy LuauHost
    {
        LuauHost host(world);
        REQUIRE(host.EvalModChunk("evil_mod", "evil.luau",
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
    world.Events().Enqueue(LuauNamedEvent{"ping"_id, 123.0});
    world.Tick(1.0 / 60.0);
    LuauRuleContext ctx{10.0, "test", {}};
    (void)world.Rules().GetOrCreate<LuauRuleContext>("dmg"_id).Execute(ctx);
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
    REQUIRE(luau.EvalModChunk("alpha", "ui", source).has_value());
    REQUIRE(luau.EvalModChunk("beta", "ui", source).has_value());
    const auto rows = luau.Options("alpha");
    REQUIRE(rows.size() == 7);
    CHECK(rows.front().initial == 1);
    CHECK(rows[1].visible_when == "enabled");
    CHECK(rows[3].parent == "section");
    CHECK(rows[3].choices.back() == "Blue");
    CHECK_FALSE(luau.ActivateOption("alpha", "color", 0).has_value());
    CHECK(luau.ActivateOption("alpha", "enabled", 1).has_value());
    const auto saved = world.ModSaves();
    CHECK(luau.ActivateOption("alpha", "enabled", 0).has_value());
    CHECK(luau.ActivateOption("alpha", "check").value_or("") == "false");
    CHECK(luau.ActivateOption("beta", "check").value_or("") == "unknown");
    world.ModSaves() = saved;
    luau.RestoreModSaves();
    CHECK(luau.ActivateOption("alpha", "check").value_or("") == "true");
    CHECK_FALSE(luau.ReloadMod("alpha", "ui.action {").has_value());
    CHECK(luau.ActivateOption("alpha", "check").value_or("") == "true");
    REQUIRE(luau.ReloadMod("alpha", R"luau(
        ui.action { id = "check", label = "Check", on_press = function() return "reloaded" end }
    )luau")
                .has_value());
    CHECK(luau.Options("alpha").size() == 1);
    CHECK_FALSE(luau.ActivateOption("alpha", "enabled", 0).has_value());
    CHECK(luau.ActivateOption("alpha", "check").value_or("") == "reloaded");
    CHECK_FALSE(luau.EvalModChunk("alpha", "duplicate", source).has_value());
    CHECK_FALSE(luau.EvalModChunk("invalid", "parent", "ui.section{id='x',label='Test',parent='x'}").has_value());
    CHECK_FALSE(luau.EvalModChunk("invalid", "number", "ui.slider{id='x',label='Test',min=0/0}").has_value());
    CHECK(luau.Options("invalid").empty());
}

TEST_CASE("luau_mod_test: invalid rule results fail atomically and quarantine") {
    SimWorld world;
    LuauHost luau{world};
    CHECK_FALSE(luau.TakeRuleError().has_value());

    // Valid rules before and after a failing rule keep deterministic stage/priority order.
    REQUIRE(luau.EvalModChunk("atomic_mod", "control.luau", R"luau(
        rules.add("atomic_pipe", "good_before", "before", -5, function(v, c)
            return v + 10, c
        end)
        rules.add("atomic_pipe", "bad_cancel", "resolve", 0, function(v, c)
            return v + 5, "invalid"
        end)
        rules.add("atomic_pipe", "good_after", "after", 5, function(v, c)
            return v * 2, c
        end)
    )luau")
                .has_value());

    auto& atomic_pipe = world.Rules().GetOrCreate<LuauRuleContext>("atomic_pipe"_id);
    CHECK(atomic_pipe.size() == 3u);
    LuauRuleContext atomic_ctx{5.0, "hit", {}};
    REQUIRE(atomic_pipe.Execute(atomic_ctx));
    CHECK(atomic_ctx.value == doctest::Approx(30.0));
    auto atomic_error = luau.TakeRuleError();
    REQUIRE(atomic_error.has_value());
    CHECK(atomic_error->message.contains("atomic_mod"));
    CHECK(atomic_error->message.contains("bad_cancel"));
    CHECK(atomic_error->message.contains("cancelled"));
    CHECK_FALSE(luau.TakeRuleError().has_value());

    // Quarantined rule is skipped on later ticks without touching other rules or logging again.
    LuauRuleContext atomic_repeat{5.0, "hit", {}};
    REQUIRE(atomic_pipe.Execute(atomic_repeat));
    CHECK(atomic_repeat.value == doctest::Approx(30.0));
    CHECK(atomic_pipe.size() == 3u);
    CHECK_FALSE(luau.TakeRuleError().has_value());

    // Non-finite and wrong-type results reject both out parameters.
    REQUIRE(luau.EvalModChunk("nan_mod", "control.luau", R"luau(
        rules.add("nan_pipe", "nan_rule", "resolve", 0, function(v, c)
            return 0 / 0, c
        end)
    )luau")
                .has_value());
    auto& nan_pipe = world.Rules().GetOrCreate<LuauRuleContext>("nan_pipe"_id);
    LuauRuleContext nan_ctx{7.0, "hit", {}};
    REQUIRE(nan_pipe.Execute(nan_ctx));
    CHECK(nan_ctx.value == doctest::Approx(7.0));
    auto nan_error = luau.TakeRuleError();
    REQUIRE(nan_error.has_value());
    CHECK(nan_error->message.contains("nan_mod"));
    CHECK(nan_error->message.contains("nan_rule"));
    CHECK(nan_error->message.contains("finite"));
    CHECK_FALSE(luau.TakeRuleError().has_value());

    REQUIRE(luau.EvalModChunk("inf_mod", "control.luau", R"luau(
        rules.add("inf_pipe", "inf_rule", "resolve", 0, function(v, c)
            return 1 / 0, c
        end)
    )luau")
                .has_value());
    auto& inf_pipe = world.Rules().GetOrCreate<LuauRuleContext>("inf_pipe"_id);
    LuauRuleContext inf_ctx{8.0, "hit", {}};
    REQUIRE(inf_pipe.Execute(inf_ctx));
    CHECK(inf_ctx.value == doctest::Approx(8.0));
    auto inf_error = luau.TakeRuleError();
    REQUIRE(inf_error.has_value());
    CHECK(inf_error->message.contains("inf_mod"));
    CHECK(inf_error->message.contains("inf_rule"));
    CHECK(inf_error->message.contains("finite"));
    CHECK_FALSE(luau.TakeRuleError().has_value());

    REQUIRE(luau.EvalModChunk("string_mod", "control.luau", R"luau(
        rules.add("string_pipe", "string_rule", "resolve", 0, function(v, c)
            return "not a number", true
        end)
    )luau")
                .has_value());
    auto& string_pipe = world.Rules().GetOrCreate<LuauRuleContext>("string_pipe"_id);
    LuauRuleContext string_ctx{9.0, "hit", {}};
    REQUIRE(string_pipe.Execute(string_ctx));
    CHECK(string_ctx.value == doctest::Approx(9.0));
    auto string_error = luau.TakeRuleError();
    REQUIRE(string_error.has_value());
    CHECK(string_error->message.contains("string_mod"));
    CHECK(string_error->message.contains("string_rule"));
    CHECK(string_error->message.contains("got string"));
    CHECK_FALSE(luau.TakeRuleError().has_value());

    // Runtime exceptions preserve both outputs and quarantine the rule.
    REQUIRE(luau.EvalModChunk("exception_mod", "control.luau", R"luau(
        rules.add("exception_pipe", "exception_rule", "resolve", 0, function(v, c)
            error("rule exploded")
        end)
    )luau")
                .has_value());
    auto& exception_pipe = world.Rules().GetOrCreate<LuauRuleContext>("exception_pipe"_id);
    LuauRuleContext exception_ctx{11.0, "hit", {}};
    REQUIRE(exception_pipe.Execute(exception_ctx));
    CHECK(exception_ctx.value == doctest::Approx(11.0));
    auto exception_error = luau.TakeRuleError();
    REQUIRE(exception_error.has_value());
    CHECK(exception_error->message.contains("exception_mod"));
    CHECK(exception_error->message.contains("exception_rule"));
    CHECK(exception_error->message.contains("rule exploded"));
    CHECK_FALSE(luau.TakeRuleError().has_value());

    const usize used_after_failure = luau.MemoryUsed();
    LuauRuleContext exception_repeat{11.0, "hit", {}};
    REQUIRE(exception_pipe.Execute(exception_repeat));
    CHECK(exception_repeat.value == doctest::Approx(11.0));
    CHECK(luau.MemoryUsed() == used_after_failure);
    CHECK_FALSE(luau.TakeRuleError().has_value());

    // Instruction quota exhaustion inside a rule is isolated and quarantined too.
    REQUIRE(luau.EvalModChunk("quota_mod", "control.luau", R"luau(
        rules.add("quota_pipe", "quota_rule", "resolve", 0, function(v, c)
            while true do end
        end)
    )luau")
                .has_value());
    auto& quota_pipe = world.Rules().GetOrCreate<LuauRuleContext>("quota_pipe"_id);
    LuauRuleContext quota_ctx{12.0, "hit", {}};
    REQUIRE(quota_pipe.Execute(quota_ctx));
    CHECK(quota_ctx.value == doctest::Approx(12.0));
    auto quota_error = luau.TakeRuleError();
    REQUIRE(quota_error.has_value());
    CHECK(quota_error->message.contains("quota_mod"));
    CHECK(quota_error->message.contains("quota_rule"));
    CHECK(quota_error->message.contains("quota"));
    CHECK_FALSE(luau.TakeRuleError().has_value());

    LuauRuleContext quota_repeat{12.0, "hit", {}};
    REQUIRE(quota_pipe.Execute(quota_repeat));
    CHECK(quota_repeat.value == doctest::Approx(12.0));
    CHECK_FALSE(luau.TakeRuleError().has_value());

    // Cancelled=true from a preceding rule stays unchanged when a later rule returns an invalid cancel.
    REQUIRE(luau.EvalModChunk("cancel_mod", "control.luau", R"luau(
        rules.add("cancel_pipe", "cancel_true", "before", 0, function(v, c)
            return nil, true
        end)
        rules.add("cancel_pipe", "bad_after", "after", 0, function(v, c)
            return 99, "bad cancel"
        end)
    )luau")
                .has_value());
    auto& cancel_pipe = world.Rules().GetOrCreate<LuauRuleContext>("cancel_pipe"_id);
    LuauRuleContext cancel_ctx{13.0, "hit", {}};
    CHECK_FALSE(cancel_pipe.Execute(cancel_ctx));
    CHECK(cancel_ctx.value == doctest::Approx(13.0));
    auto cancel_error = luau.TakeRuleError();
    REQUIRE(cancel_error.has_value());
    CHECK(cancel_error->message.contains("cancel_mod"));
    CHECK(cancel_error->message.contains("bad_after"));
    CHECK(cancel_error->message.contains("got string"));
    CHECK_FALSE(luau.TakeRuleError().has_value());

    // Nil/absent returns mean "leave unchanged", and such rules stay live.
    REQUIRE(luau.EvalModChunk("nil_mod", "control.luau", R"luau(
        rules.add("nil_pipe", "missing_return", "resolve", 0, function(v, c)
            saves.set("nil_runs", tostring((tonumber(saves.get("nil_runs")) or 0) + 1))
        end)
        rules.add("nil_pipe", "nil_cancels", "after", 0, function(v, c)
            return nil, true
        end)
    )luau")
                .has_value());
    auto& nil_pipe = world.Rules().GetOrCreate<LuauRuleContext>("nil_pipe"_id);
    LuauRuleContext nil_ctx{14.0, "hit", {}};
    CHECK_FALSE(nil_pipe.Execute(nil_ctx));
    CHECK(nil_ctx.value == doctest::Approx(14.0));
    CHECK_FALSE(luau.TakeRuleError().has_value());
    LuauRuleContext nil_repeat{14.0, "hit", {}};
    CHECK_FALSE(nil_pipe.Execute(nil_repeat));
    CHECK(nil_repeat.value == doctest::Approx(14.0));
    CHECK_FALSE(luau.TakeRuleError().has_value());
    REQUIRE(luau.EvalModChunk("nil_mod", "check_runs", R"luau(
        assert(saves.get("nil_runs") == "2")
    )luau")
                .has_value());

    REQUIRE(luau.EvalModChunk("single_mod", "control.luau", R"luau(
        rules.add("single_pipe", "single_rule", "resolve", 0, function(v, c)
            return v + 3
        end)
    )luau")
                .has_value());
    auto& single_pipe = world.Rules().GetOrCreate<LuauRuleContext>("single_pipe"_id);
    LuauRuleContext single_ctx{5.0, "hit", {}};
    REQUIRE(single_pipe.Execute(single_ctx));
    CHECK(single_ctx.value == doctest::Approx(8.0));
    CHECK_FALSE(luau.TakeRuleError().has_value());
}

TEST_CASE("luau_mod_test: rule quarantine survives failed reload and resets on success") {
    SimWorld world;
    LuauHost luau{world};

    const Str mod_id = "reload_rule_mod";
    ModScriptSet mod{};
    mod.mod_id = mod_id;
    mod.control_luau = R"luau(
        rules.add("reload_pipe", "quarantine_bad", "resolve", 0, function(v, c)
            saves.set("runs", tostring((tonumber(saves.get("runs")) or 0) + 1))
            return 0 / 0, c
        end)
        rules.add("reload_pipe", "reload_good", "resolve", 10, function(v, c)
            return v + 1, c
        end)
    )luau";
    const std::vector<ModScriptSet> mods{mod};
    auto initial = luau.RunStage2Control(mods);
    REQUIRE_MESSAGE(initial.has_value(), (initial ? "" : initial.error().message.c_str()));

    auto& pipe = world.Rules().GetOrCreate<LuauRuleContext>("reload_pipe"_id);
    LuauRuleContext first{10.0, "hit", {}};
    REQUIRE(pipe.Execute(first));
    CHECK(first.value == doctest::Approx(11.0));
    auto first_error = luau.TakeRuleError();
    REQUIRE(first_error.has_value());
    CHECK(first_error->message.contains(mod_id));
    CHECK(first_error->message.contains("quarantine_bad"));
    CHECK(first_error->message.contains("finite"));
    CHECK_FALSE(luau.TakeRuleError().has_value());
    REQUIRE(luau.EvalModChunk(mod_id, "check_runs", R"luau(
        assert(saves.get("runs") == "1")
    )luau")
                .has_value());

    LuauRuleContext second{10.0, "hit", {}};
    REQUIRE(pipe.Execute(second));
    CHECK(second.value == doctest::Approx(11.0));
    CHECK_FALSE(luau.TakeRuleError().has_value());
    REQUIRE(luau.EvalModChunk(mod_id, "check_runs_again", R"luau(
        assert(saves.get("runs") == "1")
    )luau")
                .has_value());

    // A failed reload rolls back and keeps the old rule quarantined.
    auto failed_reload = luau.ReloadMod(mod_id, R"luau(error("reload exploded"))luau");
    CHECK_FALSE(failed_reload.has_value());
    CHECK(failed_reload.error().message.contains("reload exploded"));
    CHECK(luau.ReloadGeneration(mod_id) == 0u);
    LuauRuleContext rolled_back{10.0, "hit", {}};
    REQUIRE(pipe.Execute(rolled_back));
    CHECK(rolled_back.value == doctest::Approx(11.0));
    CHECK_FALSE(luau.TakeRuleError().has_value());
    REQUIRE(luau.EvalModChunk(mod_id, "check_runs_rollback", R"luau(
        assert(saves.get("runs") == "1")
    )luau")
                .has_value());

    // A successful reload with a new good rule clears quarantine for the replacement.
    auto good_reload = luau.ReloadMod(mod_id, R"luau(
        rules.add("reload_pipe", "quarantine_bad", "resolve", 0, function(v, c)
            return v + 40, c
        end)
    )luau");
    REQUIRE_MESSAGE(good_reload.has_value(), (good_reload ? "" : good_reload.error().message.c_str()));
    CHECK(luau.ReloadGeneration(mod_id) == 1u);
    LuauRuleContext good_ctx{10.0, "hit", {}};
    REQUIRE(pipe.Execute(good_ctx));
    CHECK(good_ctx.value == doctest::Approx(50.0));
    CHECK_FALSE(luau.TakeRuleError().has_value());

    // A later reload attempt that fails again produces its own first diagnostic.
    auto failing_reload = luau.ReloadMod(mod_id, R"luau(
        rules.add("reload_pipe", "quarantine_bad", "resolve", 0, function(v, c)
            error("second failure")
        end)
    )luau");
    REQUIRE_MESSAGE(failing_reload.has_value(), (failing_reload ? "" : failing_reload.error().message.c_str()));
    LuauRuleContext failing_ctx{10.0, "hit", {}};
    REQUIRE(pipe.Execute(failing_ctx));
    CHECK(failing_ctx.value == doctest::Approx(10.0));
    auto second_error = luau.TakeRuleError();
    REQUIRE(second_error.has_value());
    CHECK(second_error->message.contains(mod_id));
    CHECK(second_error->message.contains("quarantine_bad"));
    CHECK(second_error->message.contains("second failure"));
    CHECK_FALSE(luau.TakeRuleError().has_value());
}

TEST_CASE("luau_mod_test: event_queue_subscription_lifecycle") {
    struct ProbeEvent {
        i32 value = 0;
    };

    EventQueue queue;
    std::vector<i32> seen;
    EventQueue::SubscriptionID first = EventQueue::kInvalidSubscription;
    EventQueue::SubscriptionID second = EventQueue::kInvalidSubscription;

    first = queue.Subscribe<ProbeEvent>([&](const ProbeEvent& ev) {
        seen.push_back(ev.value);
        CHECK(queue.Unsubscribe(first));
        second = queue.Subscribe<ProbeEvent>([&](const ProbeEvent& inner) { seen.push_back(inner.value + 100); });
    });

    REQUIRE(first != EventQueue::kInvalidSubscription);
    CHECK(queue.SubscriptionCount() == 1u);
    queue.Enqueue(ProbeEvent{1});
    queue.Flush();
    CHECK(seen == std::vector<i32>{1});
    CHECK(queue.SubscriptionCount() == 1u);
    CHECK_FALSE(queue.Unsubscribe(first));

    REQUIRE(second != EventQueue::kInvalidSubscription);
    queue.Enqueue(ProbeEvent{2});
    queue.Flush();
    CHECK(seen == std::vector<i32>{1, 102});
    CHECK(queue.Unsubscribe(second));
    CHECK(queue.SubscriptionCount() == 0u);
    CHECK_FALSE(queue.Unsubscribe(second));
    CHECK(queue.Subscribe<ProbeEvent>(std::function<void(const ProbeEvent&)>{}) == EventQueue::kInvalidSubscription);
}

TEST_CASE("luau_mod_test: luau_event_bridge_subscription_lifecycle") {
    SimWorld world;
    CHECK(world.Events().SubscriptionCount() == 0u);
    const Str source = R"luau(
        events.subscribe("ping", function(payload)
            saves.set("seen", tostring((tonumber(saves.get("seen")) or 0) + payload))
        end)
    )luau";

    {
        LuauHost luau{world};
        REQUIRE(luau.EvalModChunk("bridge_mod", "events.luau", source).has_value());
        CHECK(world.Events().SubscriptionCount() == 1u);
        world.Events().Enqueue(LuauNamedEvent{"ping"_id, 2.0});
        world.Events().Flush();
        REQUIRE(luau.EvalModChunk("bridge_mod", "check", R"luau(
            assert(saves.get("seen") == "2")
        )luau")
                    .has_value());

        luau.Reset();
        CHECK(world.Events().SubscriptionCount() == 0u);
        REQUIRE(luau.EvalModChunk("bridge_mod", "events.luau", source).has_value());
        CHECK(world.Events().SubscriptionCount() == 1u);

        for (i32 i = 0; i < 3; ++i) {
            luau.Reset();
            CHECK(world.Events().SubscriptionCount() == 0u);
            REQUIRE(luau.EvalModChunk("bridge_mod", "events.luau", source).has_value());
            CHECK(world.Events().SubscriptionCount() == 1u);
        }
    }
    CHECK(world.Events().SubscriptionCount() == 0u);

    // A stale queued event after teardown must not call into a dead host or retain a bridge subscription.
    world.Events().Enqueue(LuauNamedEvent{"ping"_id, 3.0});
    world.Events().Flush();
    {
        LuauHost again{world};
        REQUIRE(again.EvalModChunk("bridge_mod", "events.luau", source).has_value());
        CHECK(world.Events().SubscriptionCount() == 1u);
    }
    CHECK(world.Events().SubscriptionCount() == 0u);
}

TEST_CASE("luau_mod_test: lua_callback_registration_reentrancy_rejected") {
    SimWorld world;
    u32 cpp_runs = 0;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "target_sys"_id, [&](entt::registry&, f64) { ++cpp_runs; });

    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("guard_mod", "control.luau", R"luau(
        local function rejected(fn)
            local ok = pcall(fn)
            assert(not ok, "expected callback-time mutation rejection")
        end

        events.subscribe("probe", function(payload)
            rejected(function() events.subscribe("probe", function() end) end)
            rejected(function() events.subscribe("nested_event", function() end) end)
            rejected(function() rules.add("guard_pipe", "nested_rule", "resolve", 0, function(v, c) return v, c end) end)
            rejected(function() systems.register("Sim", "nested_sys", function() end) end)
            rejected(function() systems.replace("target_sys", function() end) end)
            local seen = (tonumber(saves.get("probe_seen")) or 0) + 1
            saves.set("probe_seen", tostring(seen))
            if payload == 10 then events.emit("probe", 11) end
        end)

        rules.add("guard_pipe", "guard_rule", "resolve", 0, function(v, c)
            local function reject_same(value, cancelled)
                return value, cancelled
            end
            rejected(function() rules.add("guard_pipe", "nested_rule", "resolve", 0, reject_same) end)
            rejected(function() rules.add("other_pipe", "nested_rule", "resolve", 0, reject_same) end)
            rejected(function() events.subscribe("nested_from_rule", function() end) end)
            rejected(function() systems.register("Sim", "nested_from_rule", function() end) end)
            rejected(function() systems.replace("target_sys", function() end) end)
            saves.set("rule_seen", tostring((tonumber(saves.get("rule_seen")) or 0) + 1))
            return v + 1, c
        end)

        systems.register("Sim", "guard_sys", function(dt)
            rejected(function() systems.register("Sim", "nested_from_sys", function() end) end)
            rejected(function() systems.replace("guard_sys", function() end) end)
            rejected(function() events.subscribe("nested_from_sys", function() end) end)
            rejected(function() rules.add("guard_pipe", "nested_from_sys", "resolve", 0, function(x, y) return x, y end) end)
            local seen = (tonumber(saves.get("sys_seen")) or 0) + 1
            saves.set("sys_seen", tostring(seen))
            if seen == 1 then events.emit("probe", 10) end
            saves.set("sys_dt", tostring(dt))
        end)
    )luau")
                .has_value());

    CHECK(world.Events().SubscriptionCount() == 1u);
    auto& pipe = world.Rules().GetOrCreate<LuauRuleContext>("guard_pipe"_id);
    CHECK(pipe.size() == 1u);
    LuauRuleContext rule_ctx{10.0, "hit", {}};
    REQUIRE(pipe.Execute(rule_ctx));
    CHECK(rule_ctx.value == doctest::Approx(11.0));
    CHECK(pipe.size() == 1u);
    CHECK_FALSE(luau.TakeRuleError().has_value());

    world.Tick(1.0 / 60.0);
    world.Tick(1.0 / 60.0);
    CHECK(cpp_runs == 2u);
    CHECK(world.Events().SubscriptionCount() == 1u);
    CHECK_FALSE(world.Scheduler().DisableSystem("nested_sys"_id));
    CHECK_FALSE(world.Scheduler().DisableSystem("nested_from_rule"_id));
    CHECK_FALSE(world.Scheduler().DisableSystem("nested_from_sys"_id));
    CHECK_FALSE(world.Scheduler().DisableSystem("nested_rule"_id));
    REQUIRE(luau.EvalModChunk("guard_mod", "check", R"luau(
        assert(saves.get("rule_seen") == "1")
        assert(saves.get("sys_seen") == "2")
        assert(saves.get("probe_seen") == "2")
        assert(saves.get("sys_dt") ~= nil)
    )luau")
                .has_value());

    // Registration outside callbacks stays live.
    REQUIRE(luau.EvalModChunk("guard_mod", "post", R"luau(
        systems.register("Sim", "late_sys", function() end)
        rules.add("guard_pipe", "late_rule", "after", 0, function(v, c) return v, c end)
    )luau")
                .has_value());
    CHECK(pipe.size() == 2u);
    CHECK(world.Scheduler().UnregisterSystem("late_sys"_id));
    CHECK_FALSE(world.Scheduler().UnregisterSystem("late_sys"_id));
}

TEST_CASE("luau_mod_test: rules are mod-scoped and native rules survive reload") {
    SimWorld world;
    LuauHost luau{world};

    auto* pipe = world.Rules().TryGetOrCreate<LuauRuleContext>("scoped_pipe"_id);
    REQUIRE(pipe != nullptr);
    // Native rule uses the unsuffixed overload (empty owner).
    pipe->AddRule("shared_name"_id, RuleStage::Resolve, 0, [](LuauRuleContext& ctx, bool&) { ctx.value += 1.0; });
    CHECK(pipe->size() == 1u);

    REQUIRE(luau.EvalModChunk("alpha", "control.luau", R"luau(
        rules.add("scoped_pipe", "shared_name", "resolve", 0, function(v, c)
            return v + 10, c
        end)
    )luau")
                .has_value());
    REQUIRE(luau.EvalModChunk("beta", "control.luau", R"luau(
        rules.add("scoped_pipe", "shared_name", "resolve", 0, function(v, c)
            return v + 100, c
        end)
    )luau")
                .has_value());
    // Two mods with the same rule name and the native rule all coexist.
    CHECK(pipe->size() == 3u);

    const auto execute = [&] {
        LuauRuleContext ctx{5.0, "hit", {}};
        REQUIRE(pipe->Execute(ctx));
        return ctx.value;
    };
    CHECK(execute() == doctest::Approx(116.0));

    // Reloading alpha replaces only alpha's rule; beta and the native rule stay live.
    REQUIRE(luau.ReloadMod("alpha", R"luau(
        rules.add("scoped_pipe", "shared_name", "resolve", 0, function(v, c)
            return v + 20, c
        end)
    )luau")
                .has_value());
    CHECK(luau.ReloadGeneration("alpha") == 1u);
    CHECK(pipe->size() == 3u);
    CHECK(execute() == doctest::Approx(126.0));

    // Failed reload rolls alpha back without touching beta or the native rule.
    auto failed = luau.ReloadMod("alpha", R"luau(error("alpha reload exploded"))luau");
    REQUIRE_FALSE(failed.has_value());
    CHECK(luau.ReloadGeneration("alpha") == 1u);
    CHECK(pipe->size() == 3u);
    CHECK(execute() == doctest::Approx(126.0));

    // Teardown detaches only mod-owned rules; the native rule remains.
    luau.Reset();
    CHECK(pipe->size() == 1u);
    CHECK(execute() == doctest::Approx(6.0));
}

TEST_CASE("luau_mod_test: rules_add validates arguments and reports type mismatch") {
    SimWorld world;
    LuauHost luau{world};

    auto* validation_pipe = world.Rules().TryGetOrCreate<LuauRuleContext>("validation_pipe"_id);
    REQUIRE(validation_pipe != nullptr);
    REQUIRE(luau.EvalModChunk("validation_mod", "control.luau", R"luau(
        local function rejected(fn)
            assert(not pcall(fn), "expected rules.add validation failure")
        end
        rejected(function() rules.add("", "r", "resolve", 0, function(v, c) return v, c end) end)
        rejected(function() rules.add("validation_pipe", "", "resolve", 0, function(v, c) return v, c end) end)
        rejected(function() rules.add("validation_pipe", "r", "bogus", 0, function(v, c) return v, c end) end)
        rejected(function() rules.add("validation_pipe", "r", "resolve", 0 / 0, function(v, c) return v, c end) end)
        rejected(function() rules.add("validation_pipe", "r", "resolve", 1 / 0, function(v, c) return v, c end) end)
        rejected(function() rules.add("validation_pipe", "r", "resolve", 1.5, function(v, c) return v, c end) end)
    )luau")
                .has_value());
    CHECK(validation_pipe->size() == 0u);

    // An existing pipeline with a different context type reports a type mismatch instead of casting.
    auto* typed_pipe = world.Rules().TryGetOrCreate<i32>("typed_pipe"_id);
    REQUIRE(typed_pipe != nullptr);
    auto mismatch = luau.EvalModChunk("typed_mod", "control.luau", R"luau(
        rules.add("typed_pipe", "r", "resolve", 0, function(v, c) return v, c end)
    )luau");
    REQUIRE_FALSE(mismatch.has_value());
    CHECK(mismatch.error().message.contains("type mismatch"));
    CHECK(world.Rules().TryGetOrCreate<LuauRuleContext>("typed_pipe"_id) == nullptr);
    CHECK(typed_pipe->size() == 0u);

    // Valid stages and finite integer priorities still register.
    REQUIRE(luau.EvalModChunk("valid_mod", "control.luau", R"luau(
        rules.add("validation_pipe", "before_rule", "before", -5, function(v, c) return v + 1, c end)
        rules.add("validation_pipe", "resolve_rule", "resolve", 0, function(v, c) return v + 2, c end)
        rules.add("validation_pipe", "after_rule", "after", 5, function(v, c) return v * 2, c end)
    )luau")
                .has_value());
    CHECK(validation_pipe->size() == 3u);
}

TEST_CASE("luau_mod_test: callback context is scoped and repeated IDs supersede in place") {
    SimWorld world;
    LuauHost luau{world};
    REQUIRE(luau.EvalModChunk("scope", "control.luau", R"luau(
        assert(rules.tag() == nil and rules.param("bonus") == nil)
        for i = 1, 200 do
            rules.add("action", "scale", "resolve", 0, function(value, cancelled)
                assert(rules.param("missing") == nil)
                assert(rules.tag() == "walk")
                return value + i + rules.param("bonus"), cancelled
            end)
        end
        local noop = function() end
        assert(not pcall(systems.register, "unknown", "bad", noop))
        assert(not pcall(systems.register, "Sim", "bad", noop, 2147483648))
        assert(not pcall(systems.register, "Sim", "bad", noop, 0.1))
        assert(not pcall(systems.register, "Sim", "bad", noop, 0/0))
        assert(not pcall(systems.replace, "bad\0hidden", noop))
        assert(not pcall(events.emit, "bad\0alias"))
        assert(not pcall(events.subscribe, "", noop))
    )luau"));
    auto* pipeline = world.Rules().find<LuauRuleContext>("action"_id);
    REQUIRE(pipeline != nullptr);
    CHECK(pipeline->size() == 1);
    LuauRuleContext context{4, "walk", {{"bonus", 7}}};
    CHECK(pipeline->Execute(context));
    CHECK(context.value == 211);
    CHECK_FALSE(luau.TakeRuleError());
    REQUIRE(luau.EvalModChunk("scope", "verify", "assert(rules.tag() == nil and rules.param('bonus') == nil)"));
    context.tag = "swim";
    CHECK(pipeline->Execute(context));
    CHECK(luau.TakeRuleError().has_value());
    REQUIRE(luau.EvalModChunk("scope", "verify", "assert(rules.tag() == nil and rules.param('bonus') == nil)"));
    REQUIRE_FALSE(luau.ReloadMod("scope", "error('failed')"));
    CHECK(pipeline->Execute(context));
    CHECK_FALSE(luau.TakeRuleError());
}

TEST_CASE("luau_mod_test: reload publishes entity, schema, relation, event and save changes together") {
    SimWorld world;
    LuauHost luau{world};
    auto& registry = world.Registry();
    const auto actor = registry.create();
    const auto target = registry.create();
    const auto unused = registry.create();
    registry.destroy(unused);
    registry.emplace<Transform>(actor, Transform{Vec3{1, 2, 3}});
    world.Relations().SetExclusive(actor, "ally"_id, target);
    std::vector<f64> heard;
    auto listener =
        world.EventsBus().Subscribe<LuauNamedEvent>([&](const auto& event) { heard.push_back(event.payload); });
    const auto script = Str("local actor = ") + std::to_string(entt::to_integral(actor)) + R"luau(
        local target = ecs.get_relation(actor, "ally")
        assert(ecs.valid(target))
        local new = ecs.create()
        ecs.set_transform(actor, vector.create(9,8,7))
        assert(ecs.get_transform(actor).x == 9)
        assert(ecs.define_component("Power", {amount = "i32"}))
        assert(not ecs.define_component("Power", {different = "f64"}))
        assert(ecs.set_component(new, "Power", {amount = 32}))
        assert(not ecs.set_component(new, "Power", {amount = 2^31}))
        assert(ecs.get_component(new, "Power").amount == 32)
        ecs.destroy(target)
        assert(not ecs.valid(target))
        assert(ecs.get_relation(actor, "ally") == nil)
        ecs.set_relation(actor, "ally", new)
        assert(ecs.get_relation(actor, "ally") == new)
        events.emit("created", new)
        events.subscribe("created", function() end)
        saves.set("seen", "true")
        rules.add("published", "watch", "resolve", 0, function(v, c) return v,c end)
    )luau";
    const auto failed = luau.ReloadMod("preview", script + "error('discard')");
    REQUIRE_FALSE(failed);
    CHECK(failed.error().message.contains("discard"));
    world.Events().Flush();
    CHECK(heard.empty());
    CHECK(world.Events().SubscriptionCount() == 1);
    CHECK(registry.valid(target));
    CHECK(registry.get<Transform>(actor).position.x == 1);
    CHECK(world.Relations().GetExclusive(actor, "ally"_id) == target);
    CHECK(world.DynamicStorage().FindSchema("Power"_id) == nullptr);
    CHECK(world.Reflection().find("Power"_id) == nullptr);
    CHECK(world.Rules().find<LuauRuleContext>("published"_id) == nullptr);
    CHECK_FALSE(world.ModSaves().get("preview"));
    CHECK(luau.ReloadGeneration("preview") == 0);
    REQUIRE(luau.ReloadMod("preview", script));
    world.Events().Flush();
    REQUIRE(heard.size() == 1);
    const auto created = world.Relations().GetExclusive(actor, "ally"_id);
    CHECK(registry.valid(created));
    CHECK(entt::to_entity(created) == entt::to_entity(unused));
    CHECK(entt::to_integral(created) == heard.front());
    CHECK_FALSE(registry.valid(target));
    CHECK(registry.get<Transform>(actor).position.x == 9);
    CHECK(world.DynamicStorage().Has("Power"_id, created));
    CHECK(world.Reflection().find("Power"_id) != nullptr);
    CHECK(world.ModSaves().get("preview").has_value());
    CHECK(luau.ReloadGeneration("preview") == 1);
}

TEST_CASE("luau_mod_test: teardown during callbacks is safe and unregisters hooks") {
    {
        SimWorld world;
        auto host = std::make_unique<LuauHost>(world);
        REQUIRE(host->EvalModChunk("teardown_mod", "control.luau", R"luau(
            events.subscribe("ping", function(payload) end)
            systems.register("Sim", "lua_target", function(dt) end)
            rules.add("teardown_pipe", "lua_rule", "resolve", 0, function(v, c) return v, c end)
        )luau")
                    .has_value());
        CHECK(world.Events().SubscriptionCount() == 1u);

        u32 native_runs = 0;
        world.Scheduler().RegisterSystem(
            SimPhase::Sim, "killer_sys"_id,
            [&](entt::registry&, f64) {
                ++native_runs;
                host.reset();
            },
            -10);

        world.Tick(1.0 / 60.0);
        CHECK(native_runs == 1u);
        CHECK(host == nullptr);
        CHECK(world.Events().SubscriptionCount() == 0u);
        CHECK_FALSE(world.Scheduler().DisableSystem("lua_target"_id));
        CHECK_FALSE(world.Scheduler().UnregisterSystem("lua_target"_id));
        CHECK(world.Scheduler().TryRegisterSystem(SimPhase::Sim, "lua_target"_id, [](entt::registry&, f64) {}));
        auto* rules = world.Rules().TryGetOrCreate<LuauRuleContext>("teardown_pipe"_id);
        REQUIRE(rules != nullptr);
        CHECK(rules->size() == 0u);
    }

    {
        SimWorld world;
        auto host = std::make_unique<LuauHost>(world);
        REQUIRE(host->EvalModChunk("rule_teardown_mod", "control.luau", R"luau(
            rules.add("kill_pipe", "lua_rule", "resolve", 0, function(v, c)
                return v + 1, c
            end)
        )luau")
                    .has_value());
        auto& pipe = world.Rules().GetOrCreate<LuauRuleContext>("kill_pipe"_id);
        pipe.AddRule("native_kill"_id, RuleStage::Resolve, 1, [&](LuauRuleContext& ctx, bool&) {
            host.reset();
            ctx.value += 5.0;
        });

        LuauRuleContext ctx{10.0, "hit", {}};
        REQUIRE_NOTHROW(pipe.Execute(ctx));
        CHECK(host == nullptr);
        CHECK(ctx.value == doctest::Approx(16.0));

        LuauRuleContext again{10.0, "hit", {}};
        REQUIRE_NOTHROW(pipe.Execute(again));
        CHECK(again.value == doctest::Approx(15.0));
    }
}

} // namespace
