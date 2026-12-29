#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/identity.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <memory>
#include <span>
#include <vector>

namespace {

using namespace sim;
using namespace core::literals;
using Clock = std::chrono::steady_clock;

TEST_CASE("luau_mod: two_stage_loader_hot_reload_sandbox_and_docs") {
    SimRuntime world;
    u32 cpp_dis = 0;
    u32 cpp_rep = 0;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "cpp_to_disable"_id, [&](f64) { ++cpp_dis; });
    world.Scheduler().RegisterSystem(SimPhase::Sim, "cpp_to_replace"_id, [&](f64) { ++cpp_rep; });
    auto& dmg = world.Rules().GetOrCreate<LuauRuleContext>("damage_formula"_id);
    dmg.AddRule("cpp_base"_id, RuleStage::Resolve, 10, [](LuauRuleContext& c, bool&) { c.value *= 2.0; });

    LuauHost luau{world, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};
    ModScriptSet base_m{};
    ModScriptSet exp_m{};
    base_m.mod_id = "base_pack";
    base_m.data_luau =
        "local b={} for i=1,200 do table.insert(b,{type='item',id='item_'..i,power=i*5}) end data.extend(b)";
    exp_m.mod_id = "expansion_mod";
    exp_m.data_luau =
        "local b={} for i=201,300 do table.insert(b,{type='item',id='item_'..i,power=i*5}) end data.extend(b)";
    exp_m.data_updates_luau = "data.patch('item','item_1',{power=999})";
    exp_m.data_final_fixes_luau = "data.patch('item','item_1',{finalized=true})";
    exp_m.control_luau = R"luau(
        assert(systems.disable("cpp_to_disable") == true)
        assert(systems.replace("cpp_to_replace", function(dt)
            saves.set("ticks", tostring((tonumber(saves.get("ticks")) or 0) + 1))
        end) == true)
        local pos = vector.create(3, 4, 5)
        assert(pos.x == 3 and pos.y == 4 and pos.z == 5)
        local buf = buffer.create(8)
        buffer.writei32(buf, 0, 1337)
        assert(buffer.readi32(buf, 0) == 1337)
        rules.add("damage_formula", "mod_bonus", "before", 5, function(v, c) return v + 25, c end)
        saves.set("quest_stage", "chapter_2")
    )luau";

    const std::array<ModScriptSet, 2> ordered{base_m, exp_m};
    REQUIRE(luau.RunStage1Data(ordered).has_value());
    CHECK(luau.Prototypes().Count("item") == 300u);
    const auto* i1 = luau.Prototypes().find("item", "item_1");
    REQUIRE((i1 && i1->numbers.at("power") == 999.0 && i1->flags.at("finalized")));

    REQUIRE(luau.RunStage2Control(ordered).has_value());
    world.Tick(1.0 / 60.0);
    CHECK((cpp_dis == 0u && cpp_rep == 0u && world.ModSaves().get("expansion_mod").has_value()));
    LuauRuleContext r1{100.0, "slash", {}};
    REQUIRE((dmg.Execute(r1) && r1.value == doctest::Approx(250.0)));

    const auto t0 = Clock::now();
    REQUIRE(luau.ReloadMod("expansion_mod", R"luau(
        assert(saves.get("quest_stage") == "chapter_2" and saves.get("ticks") == "1")
        rules.add("damage_formula", "mod_bonus", "before", 5, function(v, c) return v + 50, c end)
    )luau")
                .has_value());
    const f64 ms = std::chrono::duration<f64, std::milli>(Clock::now() - t0).count();
#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
    CHECK(ms < 100.0);
#else
    CHECK(ms < 5.0);
#endif
    LuauRuleContext r2{100.0, "slash", {}};
    REQUIRE((dmg.Execute(r2) && r2.value == doctest::Approx(300.0)));

    // Sandbox escapes & quotas blocked; host stays healthy.
    REQUIRE(luau.EvalModChunk("u", "g", "assert(os==nil and io==nil and loadfile==nil and dofile==nil)").has_value());
    CHECK_FALSE(luau.EvalModChunk("u", "trav", "require('../../etc/passwd')").has_value());
    const auto inf = luau.EvalModChunk("u", "inf", "while true do end");
    CHECK((!inf.has_value() && inf.error().message.contains("quota")));
    CHECK(luau.EvalModChunk("t", "ok", "assert(2+2==4)").has_value());

    // Docs & .d.luau emitter match implemented sandbox APIs and parse cleanly.
    const Str md = LuauHost::EmitScriptDocsMarkdown(world, "Test SDK");
    for (StrView tok : {"# Test SDK scripting reference", "## Simulation phases", "## Rule stages", "| `data` |",
                        "| `settings` |", "| `util` |", "| `script` |", "| `remote` |", "| `commands` |",
                        "| `storage` |", "| `gui` |", "| `events` |", "| `rules` |", "| `systems` |", "| `saves` |"}) {
        CHECK(md.contains(tok));
    }
    const Str dts = LuauHost::EmitDts(world, "Test SDK");
    REQUIRE(LuauHost::ValidateLuauSyntax(dts).has_value());
    for (StrView tok : {"Luau 0.751", "export type DataApi = {", "read raw: PrototypeRawMap",
                        "export type SettingsApi = {", "export type RulesApi = {", "export type SystemsApi = {",
                        "export type GuiApi = {", "export type StorageTable ="}) {
        CHECK(dts.contains(tok));
    }
}

TEST_CASE("luau_mod: data_isolation_binary_saves_kv_security_and_ui_controls") {
    // Stage 1 publishes only validated records, never saves/rules.
    {
        SimRuntime w;
        LuauHost luau{w};
        ModScriptSet m{};
        m.mod_id = "iso";
        m.data_luau = "data.extend({{type='item',id='spear',cost=2}}) saves.set('s','d') "
                      "rules.add('data_only','p','resolve',1,function(v,c) return v,c end)";
        m.data_updates_luau = "data.patch('item','spear',{cost=3})";
        m.data_final_fixes_luau = "error('cancel')";
        CHECK_FALSE(luau.RunStage1Data(std::array{m}).has_value());
        CHECK((!luau.Prototypes().find("item", "spear") && !w.ModSaves().get("iso") &&
               !w.Rules().find<LuauRuleContext>("data_only"_id)));
        m.data_final_fixes_luau.clear();
        REQUIRE(luau.RunStage1Data(std::array{m}).has_value());
        CHECK((luau.Prototypes().find("item", "spear")->numbers.at("cost") == 3.0 && !w.ModSaves().get("iso") &&
               !w.Rules().find<LuauRuleContext>("data_only"_id)));
    }

    // Binary saves, stable key order, corrupt KV rejection, and teardown UAF safety.
    {
        SimRuntime w;
        LuauHost luau{w};
        constexpr StrView kW = "saves.set('z','last') saves.set('a\\000key','x\\000y') saves.set('a','first') "
                               "assert(saves.get('a\\000key')=='x\\000y' and saves.get('a')=='first')";
        REQUIRE(luau.EvalModChunk("bin", "w", kW).has_value());
        const char exp[] = "1:a5:first\n5:a\0key3:x\0y\n1:z4:last\n";
        CHECK(std::ranges::equal(*w.ModSaves().get("bin"), std::as_bytes(std::span{exp, sizeof(exp) - 1})));
        const auto rev = luau.SaveRevision();
        REQUIRE((luau.ReloadMod("bin", kW).has_value() && luau.SaveRevision() == rev));
        for (StrView tail : {"10:truncated", "18446744073709551616:overflow", "1:a3:bad\n", "1:b2:x"}) {
            const Str in = "1:a5:first\n" + Str{tail};
            const auto bytes = fixtures::ToBytes(in);
            w.ModSaves().Set("bin", bytes);
            luau.RestoreModSaves();
            CHECK(luau.EvalModChunk("bin", "r", "assert(saves.get('a')==nil)").has_value());
            CHECK_FALSE(luau.EvalModChunk("bin", "w", "saves.set('a','other')").has_value());
            luau.PersistModSaves();
            CHECK(std::ranges::equal(*w.ModSaves().get("bin"), bytes));
        }

        const Str evil = "999999999999999999999999:abc\n3:key100:short";
        w.ModSaves().Set("evil", fixtures::ToBytes(evil));
        {
            LuauHost h{w};
            REQUIRE(h.EvalModChunk("evil", "e",
                                   "events.subscribe('ping',function(x) return x end)\n"
                                   "rules.add('dmg','r1','resolve',1,function(v,c) return v+1,c end)\n"
                                   "systems.register('Sim','tmp',function() end)\n")
                        .has_value());
        }
        w.Events().Enqueue(LuauNamedEvent{"ping"_id, 123.0});
        w.Tick(1.0 / 60.0);
        LuauRuleContext ctx{10.0, "t", {}};
        (void)w.Rules().GetOrCreate<LuauRuleContext>("dmg"_id).Execute(ctx);
        CHECK(ctx.value == doctest::Approx(10.0));
    }

    // Per-mod UI controls, restore, reload, and invalid option rejection.
    {
        SimRuntime w;
        LuauHost luau{w};
        constexpr StrView kSrc = R"luau(
            ui.toggle { id = "enabled", label = "E", default = true, on_change = function(v) saves.set("enabled", tostring(v)) end }
            ui.submenu { id = "page", label = "D", visible_when = "enabled" }
            ui.section { id = "sec", label = "M", parent = "page" }
            ui.choice { id = "col", label = "C", choices = { "A", "B" }, parent = "sec" }
            ui.int { id = "cnt", label = "Cnt", min = -5, max = 10, step = 3 }
            ui.slider { id = "sc", label = "S" }
            ui.action { id = "chk", label = "Ck", on_press = function() return saves.get("enabled") or "unknown" end }
        )luau";
        REQUIRE((luau.EvalModChunk("a", "ui", kSrc).has_value() && luau.EvalModChunk("b", "ui", kSrc).has_value()));
        CHECK((luau.Options("a").size() == 7u && !luau.ActivateOption("a", "col", 0).has_value() &&
               luau.ActivateOption("a", "enabled", 1).has_value()));
        const auto saved = w.ModSaves();
        CHECK((luau.ActivateOption("a", "enabled", 0).has_value() &&
               luau.ActivateOption("a", "chk").value_or("") == "false" &&
               luau.ActivateOption("b", "chk").value_or("") == "unknown"));
        w.ModSaves() = saved;
        luau.RestoreModSaves();
        CHECK(luau.ActivateOption("a", "chk").value_or("") == "true");
        CHECK_FALSE(luau.ReloadMod("a", "ui.action {").has_value());
        REQUIRE(
            luau.ReloadMod("a", "ui.action{id='chk',label='C',on_press=function() return 'reloaded' end}").has_value());
        CHECK((luau.Options("a").size() == 1u && !luau.ActivateOption("a", "enabled", 0).has_value() &&
               luau.ActivateOption("a", "chk").value_or("") == "reloaded"));
        CHECK_FALSE(luau.EvalModChunk("inv", "p", "ui.section{id='x',label='T',parent='x'}").has_value());
        CHECK_FALSE(luau.EvalModChunk("inv", "n", "ui.slider{id='x',label='T',min=0/0}").has_value());
        CHECK(luau.Options("inv").empty());
    }
}

TEST_CASE("luau_mod: rule quarantine, scoping, validation, context, and on-demand execution") {
    SimRuntime w;
    LuauHost luau{w};

    // Table-driven quarantine cases: bad cancel, NaN, Inf, string, exception, quota.
    struct BadRuleCase {
        StrView mod, pipe, body, expect_msg;
    };
    for (const auto& tc : std::array{BadRuleCase{"m1", "p1", "return v + 5, 'bad'", "cancelled"},
                                     BadRuleCase{"m2", "p2", "return 0/0, c", "finite"},
                                     BadRuleCase{"m3", "p3", "return 1/0, c", "finite"},
                                     BadRuleCase{"m4", "p4", "return 'str', true", "got string"},
                                     BadRuleCase{"m5", "p5", "error('rule exploded')", "rule exploded"},
                                     BadRuleCase{"m6", "p6", "while true do end", "quota"}}) {
        REQUIRE(luau.EvalModChunk(tc.mod, "c",
                                  "rules.add('" + Str{tc.pipe} + "','r','resolve',0,function(v,c) " + Str{tc.body} +
                                      " end)")
                    .has_value());
        auto& p = w.Rules().GetOrCreate<LuauRuleContext>(StrID{tc.pipe});
        LuauRuleContext ctx{10.0, "hit", {}};
        CHECK((p.Execute(ctx) && ctx.value == doctest::Approx(10.0)));
        const auto err = luau.TakeRuleError();
        REQUIRE((err.has_value() && err->message.contains(tc.mod) && err->message.contains(tc.expect_msg)));
        CHECK_FALSE(luau.TakeRuleError().has_value());
        // Quarantined on repeat.
        CHECK((p.Execute(ctx) && !luau.TakeRuleError().has_value()));
    }

    // Nil/absent returns stay live; sticky cancel preserved; reload resets quarantine on success only.
    REQUIRE(luau.EvalModChunk("ok_m", "c", R"luau(
        rules.add("nil_p", "noop", "resolve", 0, function() saves.set("r", tostring((tonumber(saves.get("r")) or 0) + 1)) end)
        rules.add("nil_p", "can", "after", 0, function() return nil, true end)
        rules.add("s_p", "s1", "resolve", 0, function(v) return v + 3 end)
    )luau")
                .has_value());
    LuauRuleContext nc{14.0, "h", {}};
    LuauRuleContext sc{5.0, "h", {}};
    CHECK((!w.Rules().GetOrCreate<LuauRuleContext>("nil_p"_id).Execute(nc) && nc.value == doctest::Approx(14.0)));
    CHECK((!w.Rules().GetOrCreate<LuauRuleContext>("nil_p"_id).Execute(nc) && !luau.TakeRuleError().has_value()));
    CHECK(luau.EvalModChunk("ok_m", "chk", "assert(saves.get('r')=='2')").has_value());
    CHECK((w.Rules().GetOrCreate<LuauRuleContext>("s_p"_id).Execute(sc) && sc.value == doctest::Approx(8.0)));

    REQUIRE(luau.EvalModChunk("rq", "c", "rules.add('rqp','b','resolve',0,function() return 0/0 end)").has_value());
    auto& rqp = w.Rules().GetOrCreate<LuauRuleContext>("rqp"_id);
    LuauRuleContext rc{10.0, "h", {}};
    (void)rqp.Execute(rc);
    CHECK(luau.TakeRuleError().has_value());
    CHECK_FALSE(luau.ReloadMod("rq", "error('fail')").has_value());
    (void)rqp.Execute(rc);
    CHECK_FALSE(luau.TakeRuleError().has_value());
    REQUIRE(luau.ReloadMod("rq", "rules.add('rqp','b','resolve',0,function(v,c) return v+40,c end)").has_value());
    CHECK((rqp.Execute(rc) && rc.value == doctest::Approx(50.0) && !luau.TakeRuleError().has_value()));

    // Mod-scoped rules coexist with native rules; rules.add validates args & type mismatch; rules.remove &
    // rules.execute.
    auto& sp = w.Rules().GetOrCreate<LuauRuleContext>("scoped"_id);
    sp.AddRule("shared"_id, RuleStage::Resolve, 0, [](LuauRuleContext& c, bool&) { c.value += 1.0; });
    REQUIRE(luau.EvalModChunk("a", "c", "rules.add('scoped','shared','resolve',0,function(v,c) return v+10,c end)")
                .has_value());
    REQUIRE(luau.EvalModChunk("b", "c", "rules.add('scoped','shared','resolve',0,function(v,c) return v+100,c end)")
                .has_value());
    CHECK(sp.size() == 3u);
    LuauRuleContext spc{5.0, "h", {}};
    CHECK((sp.Execute(spc) && spc.value == doctest::Approx(116.0)));
    REQUIRE(
        luau.ReloadMod("a", "rules.add('scoped','shared','resolve',0,function(v,c) return v+20,c end)").has_value());
    spc.value = 5.0;
    CHECK((sp.Execute(spc) && spc.value == doctest::Approx(126.0)));

    (void)w.Rules().TryGetOrCreate<i32>("int_pipe"_id);
    CHECK(luau.EvalModChunk("v", "tm", "rules.add('int_pipe','r','resolve',0,function(v,c) return v,c end)")
              .error()
              .message.contains("type mismatch"));
    REQUIRE(luau.EvalModChunk("v", "args", R"luau(
        local f = function(v,c) return v,c end
        assert(not pcall(rules.add, "", "r", "resolve", 0, f))
        assert(not pcall(rules.add, "vp", "", "resolve", 0, f))
        assert(not pcall(rules.add, "vp", "r", "bogus", 0, f))
        assert(not pcall(rules.add, "vp", "r", "resolve", 0/0, f))
        assert(not pcall(rules.add, "vp", "r", "resolve", 1.5, f))
        assert(rules.tag() == nil and rules.param("x") == nil)
        local ev, ec = rules.execute("custom_dlc", 42, "init")
        assert(ev == 42 and ec == false)
        rules.add("custom_dlc", "sc", "resolve", 1, function(v, c)
            if rules.tag() == "boost" then return v * (rules.param("m") or 1), c end
            return v, true
        end)
        local bv, bc = rules.execute("custom_dlc", 10, "boost", { m = 4 })
        assert(bv == 40 and bc == false)
        local hv, hc = rules.execute("custom_dlc", 10, "halt")
        assert(hv == 10 and hc == true)
        assert(rules.remove("custom_dlc", "sc") == true and rules.remove("custom_dlc", "sc") == false)
        assert(rules.remove("scoped", "shared") == false)
    )luau")
                .has_value());
    luau.Reset();
    CHECK(sp.size() == 1u);
}

TEST_CASE("luau_mod: events, callback reentrancy, atomic reload, teardown, and system overrides") {
    // Bridge subscription lifecycle + callback reentrancy rejection + atomic reload publication.
    {
        SimRuntime w;
        LuauHost luau{w};
        u32 cpp_runs = 0;
        w.Scheduler().RegisterSystem(SimPhase::Sim, "target"_id, [&](f64) { ++cpp_runs; });

        REQUIRE(luau.EvalModChunk("g", "c", R"luau(
            local function rej(fn) assert(not pcall(fn)) end
            events.subscribe("probe", function(p)
                rej(function() events.subscribe("probe", function() end) end)
                rej(function() rules.add("gp", "n", "resolve", 0, function(v,c) return v,c end) end)
                rej(function() systems.register("Sim", "ns", function() end) end)
                rej(function() systems.disable("target") end)
                rej(function() systems.enable("target") end)
                saves.set("ps", tostring((tonumber(saves.get("ps")) or 0) + 1))
                if p == 10 then events.emit("probe", 11) end
            end)
            rules.add("gp", "gr", "resolve", 0, function(v, c)
                rej(function() rules.add("gp", "nr", "resolve", 0, function(x,y) return x,y end) end)
                rej(function() events.subscribe("nr", function() end) end)
                return v + 1, c
            end)
            systems.register("Sim", "gs", function()
                rej(function() systems.register("Sim", "ns2", function() end) end)
                rej(function() systems.replace("gs", function() end) end)
                rej(function() systems.disable("target") end)
                local s = (tonumber(saves.get("ss")) or 0) + 1
                saves.set("ss", tostring(s))
                if s == 1 then events.emit("probe", 10) end
            end)
        )luau")
                    .has_value());

        LuauRuleContext rc{10.0, "h", {}};
        CHECK((w.Rules().GetOrCreate<LuauRuleContext>("gp"_id).Execute(rc) && rc.value == doctest::Approx(11.0)));
        w.Tick(1.0 / 60.0);
        w.Tick(1.0 / 60.0);
        CHECK((cpp_runs == 2u && w.Events().SubscriptionCount() == 1u));
        CHECK(luau.EvalModChunk("g", "chk", "assert(saves.get('ss')=='2' and saves.get('ps')=='2')").has_value());

        // Atomic reload discards all mutations on error, publishes all together on success.
        std::vector<f64> heard;
        auto sub = w.EventsBus().Subscribe<LuauNamedEvent>([&](const auto& e) {
            if (e.name == "created"_id) heard.push_back(e.payload);
        });
        const Str script = "events.emit('created', 42) saves.set('k','v') "
                           "rules.add('pub','w','resolve',0,function(v,c) return v+3,c end) "
                           "systems.register('Sim','pub_s',function() end)";
        CHECK_FALSE(luau.ReloadMod("pv", script + " error('discard')").has_value());
        w.Events().Flush();
        CHECK((heard.empty() && !w.Rules().find<LuauRuleContext>("pub"_id) && !w.Scheduler().HasSystem("pub_s"_id) &&
               !w.ModSaves().get("pv")));
        REQUIRE(luau.ReloadMod("pv", script).has_value());
        w.Events().Flush();
        CHECK((heard == std::vector<f64>{42.0} && w.Scheduler().HasSystem("pub_s"_id) &&
               w.ModSaves().get("pv").has_value()));
    }

    // Teardown during live system & rule callbacks is safe.
    {
        SimRuntime w;
        auto h = std::make_unique<LuauHost>(w);
        REQUIRE(h->EvalModChunk("td", "c",
                                "events.subscribe('p',function() end) systems.register('Sim','ls',function() end) "
                                "rules.add('tp','lr','resolve',0,function(v,c) return v+1,c end)")
                    .has_value());
        w.Scheduler().RegisterSystem(SimPhase::Sim, "kill"_id, [&](f64) { h.reset(); }, -10);
        w.Tick(1.0 / 60.0);
        CHECK((h == nullptr && w.Events().SubscriptionCount() == 0u && !w.Scheduler().HasSystem("ls"_id)));
    }
    {
        SimRuntime w;
        auto h = std::make_unique<LuauHost>(w);
        REQUIRE(
            h->EvalModChunk("td", "c", "rules.add('kp','lr','resolve',0,function(v,c) return v+1,c end)").has_value());
        auto& p = w.Rules().GetOrCreate<LuauRuleContext>("kp"_id);
        p.AddRule("nk"_id, RuleStage::Resolve, 1, [&](LuauRuleContext& c, bool&) {
            h.reset();
            c.value += 5.0;
        });
        LuauRuleContext c1{10.0, "h", {}};
        LuauRuleContext c2{10.0, "h", {}};
        REQUIRE_NOTHROW(p.Execute(c1));
        REQUIRE_NOTHROW(p.Execute(c2));
        CHECK((c1.value == doctest::Approx(16.0) && c2.value == doctest::Approx(15.0)));
    }

    // Competing system overrides, stacked disables, foreign overrides, dormant reload, event order, and live lifecycle
    // rejection.
    {
        SimRuntime w;
        u32 nat = 0;
        u32 pre = 0;
        w.Scheduler().RegisterSystem(SimPhase::Sim, "nat"_id, [&](f64) { ++nat; });
        w.Scheduler().RegisterSystem(SimPhase::Sim, "pre"_id, [&](f64) { ++pre; });
        REQUIRE(w.Scheduler().DisableSystem("pre"_id));
        std::vector<f64> ran;
        [[maybe_unused]] auto sub = w.Events().Subscribe<LuauNamedEvent>([&](const auto& e) {
            if (e.name == "ran"_id) ran.push_back(e.payload);
        });
        {
            LuauHost luau{w};
            REQUIRE(luau.EvalModChunk("a", "c", R"luau(
                assert(systems.register("Sim", "nat", function() end) == false)
                assert(systems.replace("nat", function() events.emit("ran", 1) end) == true)
                assert(systems.replace("pre", function() events.emit("ran", 7) end) == true)
                assert(systems.register("Sim", "sh", function() events.emit("ran", 10) end, 100) == true)
                assert(systems.register("Sim", "sh", function() events.emit("ran", 11) end, 10) == true)
                assert(systems.register("PreSim", "sh", function() end, 1) == false)
                events.subscribe("ord", function() events.emit("ran", 101) end)
            )luau")
                        .has_value());
            REQUIRE(luau.EvalModChunk("b", "c", R"luau(
                assert(systems.register("Sim", "sh", function() end) == false)
                assert(systems.replace("nat", function() events.emit("ran", 2) end) == true)
                assert(systems.replace("sh", function() events.emit("ran", 200) end) == true)
                events.subscribe("ord", function() events.emit("ran", 102) end)
            )luau")
                        .has_value());

            w.Tick(1.0 / 60.0);
            CHECK((nat == 0u && pre == 0u));
            std::ranges::sort(ran);
            CHECK(ran == std::vector<f64>{2.0, 7.0, 200.0});

            // Reloading a preserves b's precedence & foreign override on sh; failed reload rolls back.
            CHECK_FALSE(luau.ReloadMod("a", "error('boom')").has_value());
            REQUIRE(luau.ReloadMod("a", "systems.replace('nat',function() events.emit('ran',3) end) "
                                        "systems.register('Sim','sh',function() events.emit('ran',12) end,10) "
                                        "events.subscribe('ord',function() events.emit('ran',103) end)")
                        .has_value());
            ran.clear();
            w.Events().Enqueue(LuauNamedEvent{"ord"_id, 0.0});
            w.Events().Flush();
            w.Events().Flush();
            CHECK(ran == std::vector<f64>{103.0, 102.0});

            // Detaching b exposes a's replacement (3) and a's sh (12), while pre returns to disabled.
            REQUIRE(luau.ReloadMod("b", "saves.set('i','1')").has_value());
            ran.clear();
            w.Tick(1.0 / 60.0);
            std::ranges::sort(ran);
            CHECK((ran == std::vector<f64>{3.0, 12.0} && pre == 0u));

            // Reload/Reset rejected during live scheduler/event/rule dispatch.
            bool rej_sys = false;
            bool rej_rule = false;
            w.Scheduler().RegisterSystem(SimPhase::Sim, "lp"_id, [&](f64) {
                rej_sys = !luau.ReloadMod("a", "saves.set('x','1')").has_value();
                luau.Reset();
            });
            w.Tick(1.0 / 60.0);
            CHECK((rej_sys && w.Scheduler().HasSystem("sh"_id)));
            REQUIRE(w.Scheduler().UnregisterSystem("lp"_id));
            auto& lp = w.Rules().GetOrCreate<LuauRuleContext>("lp"_id);
            lp.AddRule("r"_id, RuleStage::Resolve, 0, [&](LuauRuleContext&, bool&) {
                rej_rule = !luau.ReloadMod("a", "saves.set('x','1')").has_value();
            });
            LuauRuleContext lc{};
            CHECK((lp.Execute(lc) && rej_rule));

            // Failed reload restores override of dormant system.
            REQUIRE(luau.ReloadMod("b", "systems.replace('sh',function() events.emit('ran',99) end)").has_value());
            REQUIRE(w.Scheduler().UnregisterSystem("sh"_id));
            CHECK_FALSE(luau.ReloadMod("b", "error('fail')").has_value());
            REQUIRE(w.Scheduler().TryRegisterSystem(SimPhase::Sim, "sh"_id, [&](f64) { ran.push_back(1.0); }, 0));
            ran.clear();
            w.Tick(1.0 / 60.0);
            CHECK(std::ranges::contains(ran, 99.0));
        }
        w.Tick(1.0 / 60.0);
        CHECK((nat == 1u && pre == 0u));
    }
}

TEST_CASE("luau_extensibility: systems wrap/replace/priority, structured events, and host functions") {
    SimRuntime w;
    std::vector<Str> trace;
    w.Scheduler().RegisterSystem(
        SimPhase::Sim, "alpha"_id,
        [&](f64 dt) { trace.push_back("nat_a:" + std::to_string(static_cast<i32>(dt * 100.0))); }, 50);
    w.Scheduler().RegisterSystem(SimPhase::Sim, "beta"_id, [&](f64) { trace.emplace_back("nat_b"); }, 100);

    {
        LuauHost luau{w};
        luau.RegisterHostFunction(
            "probe", "mark", [&](StrView mod, Span<const LuauScalar> args) -> Expected<std::vector<LuauScalar>, Str> {
                if (args.empty()) return std::unexpected(Str{"need arg"});
                if (const auto* s = std::get_if<Str>(args.data())) trace.push_back(*s);
                return std::vector<LuauScalar>{Str{mod}};
            });

        REQUIRE(luau.EvalModChunk("rep_m", "c", R"luau(
            assert(systems.has("alpha") and not systems.has("missing"))
            assert(not systems.wrap("missing", function(dt, n) n() end))
            assert(not systems.set_priority("missing", 1))
            local ok_ro = pcall(function() probe.mark = nil end)
            assert(not ok_ro)
            assert(systems.replace("alpha", function() probe.mark("rep_a") end))
            assert(systems.set_priority("beta", 10))
        )luau")
                    .has_value());
        REQUIRE(luau.EvalModChunk("wrap_m", "c", R"luau(
            local stale_next = nil
            assert(systems.wrap("alpha", function(dt, next_fn)
                stale_next = next_fn
                probe.mark("w_pre")
                next_fn(dt * 2.0)
                probe.mark("w_post")
            end))
            assert(systems.set_priority("beta", 20))
            events.subscribe("try_stale", function()
                assert(not pcall(function() stale_next() end))
                saves.set("stale_ok", "yes")
            end)
        )luau")
                    .has_value());

        w.Tick(0.1);
        CHECK((trace == std::vector<Str>{"nat_b", "w_pre", "rep_a", "w_post"} &&
               w.Scheduler().Priority("beta"_id) == 20));
        w.Events().Enqueue(LuauNamedEvent{"try_stale"_id, 0.0});
        w.Events().Flush();
        CHECK(luau.EvalModChunk("wrap_m", "chk", "assert(saves.get('stale_ok')=='yes')").has_value());

        // Reload rep_m without replace -> wrap_m wraps native alpha with dt*2; reload wrap_m -> restores native
        // priority 100.
        REQUIRE(luau.ReloadMod("rep_m", "saves.set('i','1')").has_value());
        trace.clear();
        w.Tick(0.1);
        CHECK(trace == std::vector<Str>{"nat_b", "w_pre", "nat_a:20", "w_post"});
        REQUIRE(luau.ReloadMod("wrap_m", "saves.set('i','1')").has_value());
        CHECK(w.Scheduler().Priority("beta"_id) == 100);

        // Structured events: subscriber table isolation, DispatchEvent avoids echo hook, trigger vs emit.
        std::vector<std::pair<StrID, bool>> obs;
        luau.SetScriptEventHook(
            [&](StrID n, Span<const std::pair<Str, LuauScalar>>, bool imm) { obs.emplace_back(n, imm); });
        REQUIRE(luau.EvalModChunk("ea", "c", R"luau(
            events.subscribe("hit", function(ev) ev.mut = true saves.set("k", ev.kind .. ":" .. tostring(ev.amt)) end)
        )luau")
                    .has_value());
        REQUIRE(luau.EvalModChunk("eb", "c", R"luau(
            events.subscribe("hit", function(ev) assert(ev.mut == nil) saves.set("b", tostring(ev.amt)) end)
        )luau")
                    .has_value());
        const std::pair<StrView, LuauScalar> flds[]{{"kind", Str{"slash"}}, {"amt", 77.0}};
        luau.DispatchEvent("hit"_id, flds);
        CHECK((obs.empty() && luau.EvalModChunk("ea", "c", "assert(saves.get('k')=='slash:77')").has_value() &&
               luau.EvalModChunk("eb", "c", "assert(saves.get('b')=='77')").has_value()));
        REQUIRE(
            luau.EvalModChunk("ea", "t", "events.trigger('hit',{kind='fire',amt=12}) assert(saves.get('k')=='fire:12')")
                .has_value());
        CHECK((obs.size() == 1u && obs[0].second == true));
        obs.clear();
        REQUIRE(luau.EvalModChunk("ea", "e", "events.emit('hit',{kind='ice',amt=5}) assert(saves.get('k')=='fire:12')")
                    .has_value());
        CHECK(obs.empty());
        w.Events().Flush();
        CHECK((obs.size() == 1u && obs[0].second == false &&
               luau.EvalModChunk("ea", "c2", "assert(saves.get('k')=='ice:5')").has_value()));

        // Retained host-function closure rejects call after removal or re-registration (generation mismatch, zero UAF).
        i32 v1c = 0;
        i32 v2c = 0;
        luau.RegisterHostFunction("eph", "ping",
                                  [&](StrView, Span<const LuauScalar> a) -> Expected<std::vector<LuauScalar>, Str> {
                                      ++v1c;
                                      return std::vector<LuauScalar>{std::get<f64>(a[0]) + 1.0};
                                  });
        REQUIRE(luau.EvalModChunk("ret", "c", R"luau(
            local r = eph.ping
            assert(r(10) == 11)
            events.subscribe("cr", function(v) saves.set("rok", pcall(r, v) and "yes" or "no") end)
            events.subscribe("cl", function(v) local ok, res = pcall(function() return eph.ping(v) end) saves.set("lok", (ok and tostring(res) or "no")) end)
        )luau")
                    .has_value());
        luau.RegisterHostFunction("eph", "ping", {});
        w.Events().Enqueue(LuauNamedEvent{"cr"_id, 20.0});
        w.Events().Flush();
        CHECK((v1c == 1 && luau.EvalModChunk("ret", "c", "assert(saves.get('rok')=='no')").has_value()));
        luau.RegisterHostFunction("eph", "ping",
                                  [&](StrView, Span<const LuauScalar> a) -> Expected<std::vector<LuauScalar>, Str> {
                                      ++v2c;
                                      return std::vector<LuauScalar>{std::get<f64>(a[0]) + 100.0};
                                  });
        w.Events().Enqueue(LuauNamedEvent{"cr"_id, 20.0});
        w.Events().Enqueue(LuauNamedEvent{"cl"_id, 20.0});
        w.Events().Flush();
        CHECK(
            (v1c == 1 && v2c == 1 &&
             luau.EvalModChunk("ret", "c", "assert(saves.get('rok')=='no' and saves.get('lok')=='120')").has_value()));
    }
    trace.clear();
    w.Tick(0.1);
    CHECK(trace == std::vector<Str>{"nat_a:10", "nat_b"});
}

TEST_CASE("luau_extensibility: Stage 0/1/2 pipeline, data.raw, require, lifecycle hooks, storage, remote RPC, and "
          "ModGuiTree") {
    SimRuntime w;
    LuauHost luau{w, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};

    // Stage 0 forbids reading settings.
    ModScriptSet bad_s0{};
    bad_s0.mod_id = "bs0";
    bad_s0.settings_luau = "local _ = settings.startup";
    CHECK(luau.RunStage0Settings(std::array{bad_s0}).error().message.contains("Stage 0"));

    // Base seed + safe require + nested prototypes + data.raw + util.deepcopy + deep-merge + collisions + lifecycle
    // hooks.
    PrototypeDb base{};
    PrototypeRecord bs{};
    bs.category = "weapon";
    bs.id = "steel_blade";
    bs.numbers["power"] = 20.0;
    {
        u32 ao = 0;
        u32 al = 0;
        u32 co = 0;
        u32 cl = 0;
        bs.tree.AppendString("atk", ao, al);
        bs.tree.AppendString("crit", co, cl);
        bs.tree.nodes.push_back({.kind = PrototypeNodeKind::Number, .number_value = 10.0});
        bs.tree.nodes.push_back({.kind = PrototypeNodeKind::Number, .number_value = 5.0});
        bs.tree.table_entries.push_back({ao, al, 0u});
        bs.tree.table_entries.push_back({co, cl, 1u});
        bs.tree.nodes.push_back({.kind = PrototypeNodeKind::Table, .child_offset = 0u, .child_count = 2u});
        bs.nested["stats"] = 2u;
    }
    base.Upsert(std::move(bs), "base");

    auto pm =
        io::MakeMemoryMount({{"scripts/helpers/loot.luau",
                              fixtures::ToBytes("return { drop = function(id) return { id = id, rate = 50 } end }")}});
    REQUIRE(pm.has_value());
    luau.SetModMount("pack_a", *pm);

    ModScriptSet ma{};
    ma.mod_id = "pack_a";
    ma.version = "1.0.0";
    ma.settings_luau = R"luau(
        data.extend({
            { type = "bool-setting", id = "hard", scope = "startup", default_value = false, order = "a" },
            { type = "int-setting", id = "xp", scope = "startup", default_value = 2, min_value = 1, max_value = 10, order = "b" },
            { type = "double-setting", id = "drop", scope = "runtime-global", default_value = 1.0, min_value = 0.5, max_value = 5.0, order = "c" },
            { type = "string-setting", id = "theme", scope = "runtime-per-user", default_value = "amber", allowed_values = { "amber", "slate" }, order = "d" },
        })
    )luau";
    ma.settings_updates_luau = "assert(data.patch('int-setting','xp',{default_value=3}))";
    ma.data_luau = R"luau(
        assert(settings.startup["hard"].value == true and settings.startup["xp"].value == 5)
        assert(not pcall(function() return settings.global end) and not pcall(function() return settings.player end))
        assert(not pcall(function() settings.startup["xp"].value = 99 end))
        local loot = require("helpers.loot")
        assert(not pcall(function() require("../secret") end) and not pcall(function() require("./helpers/loot") end))
        local sword = data.raw.weapon.steel_blade
        assert(sword.power == 20 and sword.stats.atk == 10 and sword.stats.crit == 5)
        local clone = util.deepcopy(sword)
        clone.id = "mythril_blade"; clone.power = 55; clone.stats.atk = 35; clone.drops = { loot.drop("herb") }
        data.extend({ clone })
        assert(not pcall(function() data.raw.weapon = {} end))
        local cats = data.categories()
        assert(#cats >= 1 and #data.ids("weapon") == 2)
    )luau";
    ma.data_updates_luau = "assert(data.patch('weapon','steel_blade',{stats={atk=25,bonus=3}}))";
    ma.data_final_fixes_luau = R"luau(
        local s = data.get("weapon", "steel_blade")
        assert(s.stats.atk == 25 and s.stats.crit == 5 and s.stats.bonus == 3)
        s.power = 9999
        assert(data.get("weapon", "steel_blade").power == 20)
        data.extend({ { type = "weapon", id = "mythril_blade", power = 60 } })
    )luau";
    ma.control_luau = R"luau(
        assert(settings.startup["hard"].value == true and settings.global["drop"].value == 2.5)
        assert(not pcall(function() return settings.player end) and not pcall(function() data.extend({{type="x",id="y"}}) end))
        assert(data.numeric_id("weapon", "steel_blade") ~= nil)
        local cache = 0
        script.on_init(function() storage.init = true; storage.nested = { n = 7 } end)
        script.on_load(function()
            cache = storage.nested.n
            assert(not pcall(function() storage.init = false end))
            assert(not pcall(function() storage.nested.n = 9 end))
            assert(not pcall(function() saves.set("x", "1") end))
            assert(not pcall(function() events.emit("x", 1) end))
            assert(not pcall(function() gui.add(gui.root("top"), { type = "label" }) end))
        end)
        script.on_configuration_changed(function(ev)
            local ch = ev.mod_changes["pack_a"]
            storage.mig = (ch.old_version or "none") .. "->" .. (ch.new_version or "none")
        end)
        script.on_nth_tick(3, function(ev) storage.hits = (storage.hits or 0) + 1; storage.lt = ev.tick end)
        commands.add_command("probe", "p", function()
            return tostring(cache) .. ":" .. tostring(storage.hits or 0) .. ":" .. tostring(storage.lt or 0) .. ":" ..
                   tostring(storage.mig or "") .. ":" .. tostring(settings.global["drop"].value)
        end)
        gui.add(gui.root("top"), { type = "label", caption = "v1_hud" })
    )luau";

    ModSettingValues ovr{{"hard", true}, {"xp", i64{5}}, {"drop", 2.5}, {"theme", Str{"slate"}}};
    REQUIRE(luau.RunAllStagesAtomic(base, std::array{ma}, ovr).has_value());
    CHECK(
        (luau.Settings().startup_frozen && luau.Prototypes().Frozen() && luau.Prototypes().Collisions().size() == 1u));
    const auto id0 = luau.Identity();
    REQUIRE(luau.SetRuntimePerUserSetting("theme", Str{"amber"}).has_value());
    CHECK((luau.Identity() == id0 && !luau.SetRuntimePerUserSetting("theme", Str{"bad"}).has_value()));
    REQUIRE(luau.SetRuntimeGlobalSetting("drop", 4.0).has_value());
    CHECK(luau.Identity() != id0);

    REQUIRE((luau.DispatchOnInit().has_value() && luau.DispatchOnLoad().has_value()));
    for (int i = 0; i < 7; ++i) w.Tick(1.0 / 60.0);
    ConfigurationChangeData diff{};
    diff.mod_changes.push_back({"pack_a", Str{"1.0.0"}, Str{"1.1.0"}});
    REQUIRE(luau.DispatchOnConfigurationChanged(diff).has_value());
    CHECK(luau.ExecuteCommand("probe").value_or("") == "7:2:6:1.0.0->1.1.0:4");

    // Atomic rollback on Stage 2 failure + tombstoned numeric IDs preserved across remove/re-add.
    const auto myth_id = luau.RegistryMap().FindNumericId("weapon", "mythril_blade");
    REQUIRE(myth_id.has_value());
    ModScriptSet broken = ma;
    broken.data_final_fixes_luau = "data.extend({{type='weapon',id='phantom',power=9}})";
    broken.control_luau = "commands.add_command('probe','p',function() return 'BAD' end) error('s2 boom')";
    CHECK_FALSE(luau.RunAllStagesAtomic(base, std::array{broken}, ovr).has_value());
    CHECK(
        (!luau.Prototypes().find("weapon", "phantom") && luau.GuiTree().OwnedNodes("pack_a")[0]->caption == "v1_hud"));

    REQUIRE(luau.RunAllStagesAtomic(base, Span<const ModScriptSet>{}, ovr).has_value());
    CHECK((luau.RegistryMap().FindNumericId("weapon", "mythril_blade") == myth_id &&
           !luau.RegistryMap().IsActive("weapon", "mythril_blade") && luau.GuiTree().OwnedNodeCount("pack_a") == 0u));
    REQUIRE(luau.RunAllStagesAtomic(base, std::array{ma}, ovr).has_value());
    CHECK((luau.RegistryMap().FindNumericId("weapon", "mythril_blade") == myth_id &&
           luau.RegistryMap().IsActive("weapon", "mythril_blade")));

    // Versioned storage codec + legacy KV backwards compatibility + depth/size/fn limits.
    {
        SimRuntime sw;
        sw.ModSaves().Set("leg", fixtures::ToBytes("3:key5:value\n"));
        {
            LuauHost h1{sw};
            REQUIRE(h1.EvalModChunk("leg", "u",
                                    "assert(saves.get('key')=='value' and storage.key=='value') "
                                    "storage.stats={hp=120,mp=45.5,alive=true} storage.bag={'herb','tonic'}")
                        .has_value());
            REQUIRE(h1.TryPersistModSaves().has_value());
        }
        {
            LuauHost h2{sw};
            REQUIRE(
                h2.EvalModChunk("leg", "v",
                                "assert(storage.key=='value' and storage.stats.hp==120 and storage.bag[2]=='tonic')")
                    .has_value());
            REQUIRE(h2.EvalModChunk("d", "d", "local c=storage for i=1,20 do c.n={} c=c.n end").has_value());
            CHECK(h2.SerializeModStorage("d").error().message.contains("depth"));
            REQUIRE(h2.EvalModChunk("b", "b", "storage.x=string.rep('x',300000)").has_value());
            CHECK(h2.SerializeModStorage("b").error().message.contains("256 KiB"));
            REQUIRE(h2.EvalModChunk("f", "f", "storage.f=function() return 1 end").has_value());
            CHECK_FALSE(h2.SerializeModStorage("f").has_value());
        }
    }

    // Remote RPC allowlist, marshaling isolation, recursion <= 8, quota, and deterministic math.random.
    REQUIRE(luau.EvalModChunk("prov", "c", R"luau(
        remote.add_interface("calc", {
            add = function(t, d) t.v = t.v + d; return { total = t.v } end,
            rec = function(n) return n <= 0 and 0 or (1 + remote.call("calc", "rec", n - 1)) end,
            spin = function() while true do end end,
        })
    )luau")
                .has_value());
    REQUIRE(luau.EvalModChunk("call", "c", R"luau(
        assert(remote.interfaces().calc.add == true)
        local p = { v = 10 }
        assert(remote.call("calc", "add", p, 5).total == 15 and p.v == 10)
        assert(not pcall(function() remote.call("calc", "hidden") end))
        assert(not pcall(function() remote.call("calc", "add", function() end, 1) end))
        assert(remote.call("calc", "rec", 7) == 7 and not pcall(function() remote.call("calc", "rec", 9) end))
        assert(remote.remove_interface("calc") == false)
    )luau")
                .has_value());
    CHECK(luau.EvalModChunk("call", "sp", "remote.call('calc','spin')").error().message.contains("quota"));
    CHECK(luau.EvalModChunk("call", "ok", "assert(remote.call('calc','rec',2)==2)").has_value());

    SimRuntime rw1;
    SimRuntime rw2;
    LuauHost rh1{rw1};
    LuauHost rh2{rw2};
    rh1.SeedRng(123456789ULL);
    rh2.SeedRng(123456789ULL);
    constexpr StrView kRng =
        "assert(math.randomseed==nil) saves.set('s',tostring(math.random(1,9999))..','..tostring(math.random()))";
    REQUIRE((rh1.EvalModChunk("r", "r", kRng).has_value() && rh2.EvalModChunk("r", "r", kRng).has_value()));
    CHECK(std::ranges::equal(*rw1.ModSaves().get("r"), *rw2.ModSaves().get("r")));

    // Pure-data ModGuiTree, generation-checked events, and auto-teardown on reload.
    REQUIRE(luau.EvalModChunk("gm", "c", R"luau(
        local fr = gui.add(gui.root("top"), { type = "frame", caption = "P" })
        local fl = gui.add(fr, { type = "flow", horizontal = true })
        local lb = gui.add(fl, { type = "label", caption = "R" })
        gui.add(fl, { type = "button", caption = "Go" })
        gui.add(fl, { type = "slider", value = 0.5, min_value = 0, max_value = 1 })
        gui.add(fl, { type = "progress_bar", value = 0.25 })
        gui.add(fr, { type = "table", column_count = 3 })
        local sc = gui.add(fr, { type = "scroll_pane" })
        assert(gui.set(lb, { caption = "Up" }) and gui.destroy(sc))
        gui.on_click(function(ev) saves.set("clk", tostring(ev.reload_generation)) end)
        gui.on_value_changed(function(ev) saves.set("sld", tostring(ev.value)) end)
    )luau")
                .has_value());
    CHECK(luau.GuiTree().OwnedNodeCount("gm") == 7u);
    u64 bid = 0u;
    u64 sid = 0u;
    for (const auto* n : luau.GuiTree().OwnedNodes("gm")) {
        if (n->type == ModGuiNodeType::Button) bid = n->id;
        if (n->type == ModGuiNodeType::Slider) sid = n->id;
    }
    CHECK((luau.DispatchGuiEvent({bid, "gm", 0u, ModGuiEventKind::Click, 0.0, ""}).value_or(false) &&
           luau.DispatchGuiEvent({sid, "gm", 0u, ModGuiEventKind::ValueChanged, 0.75, ""}).value_or(false) &&
           luau.EvalModChunk("gm", "chk", "assert(saves.get('sld')=='0.75')").has_value()));
    CHECK_FALSE(luau.ReloadMod("gm", "gui.add(gui.root('top'),{type='label'}); error('boom')").has_value());
    CHECK(luau.GuiTree().OwnedNodeCount("gm") == 7u);
    REQUIRE(luau.ReloadMod("gm", "gui.add(gui.root('center'),{type='button',caption='N'}) "
                                 "gui.on_click(function(ev) saves.set('c2',tostring(ev.reload_generation)) end)")
                .has_value());
    const u64 b2 = luau.GuiTree().OwnedNodes("gm")[0]->id;
    CHECK((luau.GuiTree().OwnedNodeCount("gm") == 1u && !luau.GuiTree().Find(bid) &&
           !luau.DispatchGuiEvent({bid, "gm", 0u, ModGuiEventKind::Click, 0.0, ""}).value() &&
           !luau.DispatchGuiEvent({b2, "gm", 0u, ModGuiEventKind::Click, 0.0, ""}).value() &&
           luau.DispatchGuiEvent({b2, "gm", 1u, ModGuiEventKind::Click, 0.0, ""}).value() &&
           luau.EvalModChunk("gm", "chk2", "assert(saves.get('c2')=='1')").has_value()));
}

TEST_CASE("luau_mod: EnhancedCompat limits (256 KiB / 2 MiB / 128 scripts) and mod.luau fallback") {
    const LuauLimits limits = LuauLimits::EnhancedCompat();
    CHECK(limits.max_memory_bytes == usize{16u} * 1024u * 1024u);
    CHECK(limits.max_interrupt_ticks == 10'000u);
    CHECK(limits.max_failures == 3u);
    CHECK(limits.max_scripts == 128u);
    CHECK(limits.max_script_bytes == usize{256u} * 1024u);
    CHECK(limits.max_aggregate_source_bytes == usize{2u} * 1024u * 1024u);
    CHECK(limits.max_storage_bytes == usize{2u} * 1024u * 1024u);

    SimRuntime world;
    LuauHost luau{world, limits};

    // 1. Per-source 256 KiB cap enforcement.
    ModScriptSet oversized_single{};
    oversized_single.mod_id = "oversized_single";
    oversized_single.control_luau = "-- " + Str(limits.max_script_bytes, 'x');
    CHECK_FALSE(luau.RunStage2Control(std::array{oversized_single}).has_value());

    // 2. Aggregate 2 MiB source cap enforcement (each individual script <= 256 KiB).
    constexpr usize kChunkBytes = usize{240u} * 1024u;
    constexpr usize kAggregateOverflowCount = 9u; // 9 * 240 KiB = 2160 KiB > 2048 KiB
    const Str medium_chunk = "-- " + Str(kChunkBytes - 3u, 'y');
    std::vector<ModScriptSet> aggregate_overflow;
    aggregate_overflow.reserve(kAggregateOverflowCount);
    for (usize i = 0u; i < kAggregateOverflowCount; ++i) {
        ModScriptSet m{};
        m.mod_id = "agg_" + std::to_string(i);
        m.control_luau = medium_chunk;
        aggregate_overflow.push_back(std::move(m));
    }
    CHECK_FALSE(luau.RunStage2Control(aggregate_overflow).has_value());

    // 3. 128 max scripts cap enforcement.
    constexpr usize kTooManyScripts = 129u;
    std::vector<ModScriptSet> too_many;
    too_many.reserve(kTooManyScripts);
    for (usize i = 0u; i < kTooManyScripts; ++i) {
        ModScriptSet m{};
        m.mod_id = "many_" + std::to_string(i);
        m.control_luau = "local x = 1";
        too_many.push_back(std::move(m));
    }
    CHECK_FALSE(luau.RunStage2Control(too_many).has_value());

    // 4. mod.luau fallback when control.luau is absent, honoring strict source confinement.
    auto fallback_mount = io::MakeMemoryMount({
        {"scripts/mod.luau", fixtures::ToBytes("saves.set('entry', 'mod_luau_fallback')")},
    });
    REQUIRE(fallback_mount.has_value());
    const auto discovered = LuauHost::DiscoverControlScript(*(*fallback_mount), limits.max_script_bytes);
    REQUIRE((discovered.has_value() && discovered->has_value()));
    CHECK(discovered->value().contains("mod_luau_fallback"));

    luau.SetModMount("compat_mod", *fallback_mount);
    ModScriptSet compat{};
    compat.mod_id = "compat_mod";
    REQUIRE(luau.RunStage2Control(std::array{compat}).has_value());
    CHECK(luau.EvalModChunk("compat_mod", "chk", "assert(saves.get('entry') == 'mod_luau_fallback')").has_value());

    io::Vfs vfs;
    vfs.Add(*fallback_mount, 10);
    CHECK(luau.ReloadModFromFile("compat_mod", vfs, "scripts/control.luau").has_value());
    CHECK_FALSE(luau.ReloadModFromFile("compat_mod", vfs, "../escape/mod.luau").has_value());
    CHECK_FALSE(luau.ReloadModFromFile("compat_mod", vfs, "/etc/passwd").has_value());
}

} // namespace
