#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/identity.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <memory>
#include <span>
#include <vector>

namespace {

using namespace sim;
using namespace core::literals;

TEST_CASE("luau_mod: two_stage_loader, hot_reload, sandbox, docs, and binary saves") {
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
    base_m.data_luau = "data.extend({{type='item',id='item_1',power=5}})";
    exp_m.mod_id = "expansion_mod";
    exp_m.data_updates_luau = "data.patch('item','item_1',{power=999})";
    exp_m.data_final_fixes_luau = "data.patch('item','item_1',{finalized=true})";
    exp_m.control_luau = R"luau(
        assert(systems.disable("cpp_to_disable") == true)
        assert(systems.replace("cpp_to_replace", function()
            saves.set("ticks", tostring((tonumber(saves.get("ticks")) or 0) + 1))
        end) == true)
        rules.add("damage_formula", "mod_bonus", "before", 5, function(v, c) return v + 25, c end)
        saves.set("quest_stage", "chapter_2")
    )luau";

    const std::array<ModScriptSet, 2> ordered{base_m, exp_m};
    REQUIRE(luau.RunStage1Data(ordered).has_value());
    const auto* i1 = luau.Prototypes().find("item", "item_1");
    REQUIRE((i1 && i1->numbers.at("power") == 999.0 && i1->flags.at("finalized")));
    REQUIRE(luau.RunStage2Control(ordered).has_value());
    world.Tick(1.0 / 60.0);
    LuauRuleContext r1{100.0, "slash", {}};
    REQUIRE((cpp_dis == 0u && cpp_rep == 0u && dmg.Execute(r1) && r1.value == doctest::Approx(250.0)));

    REQUIRE(luau.ReloadMod("expansion_mod", R"luau(
        assert(saves.get("quest_stage") == "chapter_2" and saves.get("ticks") == "1")
        rules.add("damage_formula", "mod_bonus", "before", 5, function(v, c) return v + 50, c end)
    )luau")
                .has_value());
    LuauRuleContext r2{100.0, "slash", {}};
    REQUIRE((dmg.Execute(r2) && r2.value == doctest::Approx(300.0)));

    // Sandbox escapes & quotas blocked; host stays healthy.
    REQUIRE(luau.EvalModChunk("u", "g", "assert(os==nil and io==nil and loadfile==nil and dofile==nil)").has_value());
    CHECK_FALSE(luau.EvalModChunk("u", "trav", "require('../../etc/passwd')").has_value());
    CHECK(luau.EvalModChunk("u", "inf", "while true do end").error().message.contains("quota"));
    CHECK(luau.EvalModChunk("t", "ok", "assert(2+2==4)").has_value());

    // Docs & .d.luau emitter parse cleanly.
    CHECK(LuauHost::EmitScriptDocsMarkdown(world, "Test SDK").contains("| `data` |"));
    CHECK(LuauHost::ValidateLuauSyntax(LuauHost::EmitDts(world, "Test SDK")).has_value());

    // Binary saves & corrupt KV rejection.
    REQUIRE(luau.EvalModChunk("bin", "w", "saves.set('a\\000key','x\\000y') assert(saves.get('a\\000key')=='x\\000y')")
                .has_value());
    CHECK((luau.SaveRevision() > 0u && luau.SerializeModStorage("bin").has_value()));
    luau.PersistModSaves();
    CHECK(luau.TryPersistModSaves().has_value());
    const auto bad_kv = fixtures::ToBytes("1:a5:first\n10:truncated");
    ModSaveStore& mod_saves = world.ModSaves();
    mod_saves.Set("bin", bad_kv);
    luau.RestoreModSaves();
    CHECK(luau.EvalModChunk("bin", "r", "assert(saves.get('a')==nil)").has_value());
    CHECK_FALSE(luau.EvalModChunk("bin", "w2", "saves.set('a','other')").has_value());
}

TEST_CASE("luau_mod: rule quarantine, UI controls, callback reentrancy, and teardown safety") {
    SimRuntime w;
    LuauHost luau{w, LuauQuotas{.max_interrupt_ticks = 50'000u}};

    // Rule quarantine: NaN, Inf, exception, quota.
    for (const auto& [mod, pipe, body, msg] : std::array<std::tuple<StrView, StrView, StrView, StrView>, 4>{{
             {"m1", "p1", "return 0/0, c", "finite"},
             {"m2", "p2", "return 1/0, c", "finite"},
             {"m3", "p3", "error('rule exploded')", "rule exploded"},
             {"m4", "p4", "while true do end", "quota"},
         }}) {
        REQUIRE(luau.EvalModChunk(mod, "c",
                                  "rules.add('" + Str{pipe} + "','r','resolve',0,function(v,c) " + Str{body} + " end)")
                    .has_value());
        auto& p = w.Rules().GetOrCreate<LuauRuleContext>(StrID{pipe});
        LuauRuleContext ctx{10.0, "hit", {}};
        CHECK((p.Execute(ctx) && ctx.value == doctest::Approx(10.0)));
        const auto err = luau.TakeRuleError();
        REQUIRE((err && err->message.contains(msg)));
        CHECK((p.Execute(ctx) && !luau.TakeRuleError().has_value())); // quarantined
    }

    // UI controls + invalid rejection.
    REQUIRE(luau.EvalModChunk("ui_m", "u", R"luau(
        ui.toggle { id = "en", label = "E", default = true, on_change = function(v) saves.set("en", tostring(v)) end }
        ui.action { id = "chk", label = "Ck", on_press = function() return saves.get("en") or "none" end }
    )luau")
                .has_value());
    CHECK((luau.ActivateOption("ui_m", "en", 0).has_value() &&
           luau.ActivateOption("ui_m", "chk").value_or("") == "false"));
    CHECK_FALSE(luau.EvalModChunk("inv", "n", "ui.slider{id='x',label='T',min=0/0}").has_value());

    // Callback reentrancy rejection + atomic reload rollback.
    u32 cpp_runs = 0;
    w.Scheduler().RegisterSystem(SimPhase::Sim, "target"_id, [&](f64) { ++cpp_runs; });
    REQUIRE(luau.EvalModChunk("g", "c", R"luau(
        systems.register("Sim", "gs", function()
            assert(not pcall(function() systems.register("Sim", "ns", function() end) end))
            assert(not pcall(function() systems.disable("target") end))
        end)
    )luau")
                .has_value());
    w.Tick(1.0 / 60.0);
    CHECK(cpp_runs == 1u);

    CHECK_FALSE(luau.ReloadMod("pv", "saves.set('k','v') systems.register('Sim','pub_s',function() end) error('x')")
                    .has_value());
    CHECK((!w.Scheduler().HasSystem("pub_s"_id) && !w.ModSaves().get("pv")));

    // Teardown during live system callback is UAF-safe.
    SimRuntime tw;
    auto h = std::make_unique<LuauHost>(tw);
    REQUIRE(
        h->EvalModChunk("td", "c", "events.subscribe('p',function() end) systems.register('Sim','ls',function() end)")
            .has_value());
    tw.Scheduler().RegisterSystem(SimPhase::Sim, "kill"_id, [&](f64) { h.reset(); }, -10);
    tw.Tick(1.0 / 60.0);
    CHECK((h == nullptr && tw.Events().SubscriptionCount() == 0u && !tw.Scheduler().HasSystem("ls"_id)));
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
                if (const auto* s = std::get_if<Str>(args.data())) trace.push_back(*s);
                return std::vector<LuauScalar>{Str{mod}};
            });

        REQUIRE(luau.EvalModChunk("rep_m", "c", R"luau(
            assert(not pcall(function() probe.mark = nil end))
            assert(systems.replace("alpha", function() probe.mark("rep_a") end))
            assert(systems.set_priority("beta", 10))
        )luau")
                    .has_value());
        REQUIRE(luau.EvalModChunk("wrap_m", "c", R"luau(
            assert(systems.wrap("alpha", function(dt, next_fn)
                probe.mark("w_pre"); next_fn(dt * 2.0); probe.mark("w_post")
            end))
        )luau")
                    .has_value());
        w.Tick(0.1);
        CHECK(trace == std::vector<Str>{"nat_b", "w_pre", "rep_a", "w_post"});
        REQUIRE(luau.ReloadMod("rep_m", "saves.set('i','1')").has_value());
        trace.clear();
        w.Tick(0.1);
        CHECK(trace == std::vector<Str>{"w_pre", "nat_a:20", "w_post", "nat_b"});

        // Structured events isolation + retained host-function generation check.
        REQUIRE(
            luau.EvalModChunk("ea", "c",
                              "events.subscribe('hit',function(ev) ev.mut=true saves.set('k',tostring(ev.amt)) end)")
                .has_value());
        REQUIRE(
            luau.EvalModChunk("eb", "c", "events.subscribe('hit',function(ev) assert(ev.mut==nil) end)").has_value());
        const std::pair<StrView, LuauScalar> flds[]{{"amt", 77.0}};
        luau.DispatchEvent("hit"_id, flds);
        CHECK(luau.EvalModChunk("ea", "c", "assert(saves.get('k')=='77')").has_value());

        luau.RegisterHostFunction("eph", "ping",
                                  [](StrView, Span<const LuauScalar>) -> Expected<std::vector<LuauScalar>, Str> {
                                      return std::vector<LuauScalar>{1.0};
                                  });
        REQUIRE(luau.EvalModChunk("ret", "c",
                                  "local r = eph.ping; assert(r() == 1); events.subscribe('cr', function() "
                                  "saves.set('ok', pcall(r) and 'y' or 'n') end)")
                    .has_value());
        luau.RegisterHostFunction("eph", "ping", {});
        w.Events().Enqueue(LuauNamedEvent{"cr"_id, 0.0});
        w.Events().Flush();
        CHECK(luau.EvalModChunk("ret", "c", "assert(saves.get('ok')=='n')").has_value());
    }
    trace.clear();
    w.Tick(0.1);
    CHECK(trace == std::vector<Str>{"nat_a:10", "nat_b"});
}

TEST_CASE("luau_mod: vfs and require use only the current mod's bounded pack mount") {
    SimRuntime world;
    constexpr usize kReadLimit = 1024u;
    LuauHost luau{world, LuauQuotas{.max_script_bytes = kReadLimit}};
    auto first = io::MakeMemoryMount({{"data/name", fixtures::ToBytes("first")},
                                      {"empty", {}},
                                      {"large.luau", fixtures::ToBytes(Str(kReadLimit + 1u, ' '))},
                                      {"scripts/name.luau", fixtures::ToBytes("return vfs.read_text('data/name')")}});
    auto second = io::MakeMemoryMount({{"data/name", fixtures::ToBytes("second")},
                                       {"scripts/name.luau", fixtures::ToBytes("return vfs.read_text('data/name')")}});
    REQUIRE(first);
    REQUIRE(second);
    luau.SetModMount("a", *first);
    luau.SetModMount("b", *second);
    const auto mounted = luau.EvalModChunk("a", "mounted", R"luau(
        assert(vfs.exists("data") and vfs.is_directory("DATA/") and vfs.is_directory("."))
        assert(vfs.resolve_path("./DATA\\NAME") == "data/name" and vfs.file_size("data/name") == 5)
        assert(not vfs.is_directory("data/name") and vfs.file_size("data") == nil)
        assert(vfs.read_text("empty") == "" and vfs.read_text("data") == nil)
        assert(vfs.exists("large.luau") and vfs.read_text("large.luau") == nil)
        assert(not pcall(require, "large") and not pcall(require, "missing"))
        assert(require("NAME.LUAU") == "first")
        for _, path in {"missing", "../data/name", "/data/name", "C:/data/name", "data/name\000"} do
            assert(not vfs.exists(path) and not vfs.is_directory(path) and vfs.file_size(path) == nil)
            assert(vfs.resolve_path(path) == nil and vfs.read_text(path) == nil)
        end
        assert(not pcall(vfs.exists, 1) and not pcall(function() vfs.read_text = nil end))
    )luau");
    REQUIRE_MESSAGE(mounted.has_value(), (mounted ? Str{} : mounted.error().message));
    CHECK(luau.EvalModChunk("b", "isolated", "assert(require('name') == 'second' and not vfs.exists('empty'))")
              .has_value());
    luau.SetModMount("a", nullptr);
    CHECK(luau.EvalModChunk("a", "detached", "assert(vfs.read_text('data/name') == nil and not pcall(require, 'name'))")
              .has_value());
    luau.SetModMount("a", *second);
    CHECK(luau.EvalModChunk("a", "replaced", "assert(require('name') == 'second')").has_value());
}

TEST_CASE("luau_extensibility: Stage 0/1/2 pipeline, storage, ModGuiTree, quotas, and capability namespaces") {
    SimRuntime w;
    LuauHost luau{w, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};

    ModScriptSet bad_s0{};
    bad_s0.mod_id = "bs0";
    bad_s0.settings_luau = "local _ = settings.startup";
    CHECK(luau.RunStage0Settings(std::array{bad_s0}).error().message.contains("Stage 0"));

    PrototypeDb base{};
    PrototypeRecord bs{};
    bs.category = "weapon";
    bs.id = "steel_blade";
    bs.numbers["power"] = 20.0;
    base.Upsert(std::move(bs), "base");

    auto pm = io::MakeMemoryMount({{"scripts/helpers/loot.luau", fixtures::ToBytes("return { val = 50 }")}});
    REQUIRE(pm);
    luau.SetModMount("pack_a", *pm);

    ModScriptSet ma{};
    ma.mod_id = "pack_a";
    ma.version = "1.0.0";
    ma.settings_luau = R"luau(
        data.extend({
            { type = "int-setting", id = "xp", scope = "startup", default_value = 2, min_value = 1, max_value = 10 },
            { type = "double-setting", id = "drop", scope = "runtime-global", default_value = 1.0, min_value = 0.5, max_value = 5.0 },
        })
    )luau";
    ma.data_luau = R"luau(
        assert(vfs.exists("scripts/helpers/loot.luau"))
        assert(settings.startup["xp"].value == 5 and require("helpers.loot").val == 50)
        assert(not pcall(function() require("../secret") end))
        local c = util.deepcopy(data.raw.weapon.steel_blade); c.id = "mythril_blade"; c.power = 55
        data.extend({ c })
    )luau";
    ma.control_luau = R"luau(
        script.on_init(function() storage.n = 7 end)
        script.on_load(function() assert(not pcall(function() storage.n = 9 end)) end)
        script.on_nth_tick(3, function() storage.hits = (storage.hits or 0) + 1 end)
        commands.add_command("probe", "p", function() return tostring(storage.n) .. ":" .. tostring(storage.hits or 0) end)
        local b = gui.add(gui.root("top"), { type = "button", caption = "Go" })
        gui.on_click(function(ev) saves.set("clk", tostring(ev.reload_generation)) end)
    )luau";

    ModSettingValues ovr{{"xp", i64{5}}, {"drop", 2.5}};
    REQUIRE(luau.RunAllStagesAtomic(base, std::array{ma}, ovr).has_value());
    const PrototypeRegistryMap& rmap = luau.RegistryMap();
    auto reg_active = [](const auto& host) { return host.RegistryMap().IsActive("weapon", "steel_blade"); };
    CHECK((!luau.Identity().ToHex().empty() && luau.Prototypes().Collisions().empty() &&
           !luau.Settings().specs.empty() && rmap.IsActive("weapon", "steel_blade") && reg_active(luau)));
    CHECK(luau.SetRuntimeGlobalSetting("drop", 3.0).has_value());
    CHECK_FALSE(luau.SetRuntimePerUserSetting("drop", 3.0).has_value());
    luau.SetScriptEventHook({});
    luau.SetPrototypesChangedHook({});
    CHECK(luau.DispatchOnConfigurationChanged(ConfigurationChangeData{}).has_value());
    luau.CollectModGarbage("pack_a");
    REQUIRE((luau.DispatchOnInit().has_value() && luau.DispatchOnLoad().has_value()));
    for (int i = 0; i < 6; ++i) w.Tick(1.0 / 60.0);
    CHECK(luau.ExecuteCommand("probe").value_or("") == "7:2");

    // Atomic Stage 2 rollback preserves v1 prototypes and GUI.
    ModScriptSet broken = ma;
    broken.control_luau = "error('s2 boom')";
    CHECK_FALSE(luau.RunAllStagesAtomic(base, std::array{broken}, ovr).has_value());
    CHECK(luau.GuiTree().OwnedNodeCount("pack_a") == 1u);
    const u64 bid = luau.GuiTree().OwnedNodes("pack_a")[0]->id;
    CHECK(luau.DispatchGuiEvent({bid, "pack_a", 0u, ModGuiEventKind::Click, 0.0, ""}).value_or(false));

    // Unlimited defaults vs strict cap + mod.luau fallback.
    CHECK((LuauQuotas{}.max_memory_bytes == 0u && LuauLimits::EnhancedCompat().max_scripts == 0u));
    auto fb = io::MakeMemoryMount({{"scripts/mod.luau", fixtures::ToBytes("saves.set('entry','fb')")}});
    REQUIRE(fb);
    io::Vfs vfs;
    vfs.Add(*fb, 10);
    CHECK((LuauHost::DiscoverControlScript(**fb).has_value() &&
           luau.ReloadModFromFile("fb_mod", vfs, "scripts/control.luau").has_value() &&
           !luau.ReloadModFromFile("fb_mod", vfs, "../escape/mod.luau").has_value()));

    // Capability namespaces, timers, and game_hooks.
    REQUIRE(luau.EvalModChunk("caps", "c", R"luau(
        assert(render.set_feature("bloom", true) == false and not pcall(function() render.set_feature = nil end))
        timers.after(0.05, function() saves.set("t", "1") end)
        game_hooks.on("sc", function(v, _t, _c) return v * 2, true end, 20)
    )luau")
                .has_value());
    w.Tick(0.05);
    CHECK((luau.EvalModChunk("caps", "c2", "assert(saves.get('t')=='1')").has_value() &&
           luau.InvokeGameHook("sc", 10.0, "b").first == doctest::Approx(20.0)));
}

TEST_CASE("luau_mod: data and rollback snapshots isolate the edited prototype category") {
    PrototypeDb base;
    for (const StrView category : {StrView{"item"}, StrView{"weapon"}}) {
        PrototypeRecord rec{};
        rec.category = category;
        rec.id = "test";
        base.Upsert(std::move(rec), "base");
    }
    base.Freeze();
    auto stage = base.BeginDataStage();
    CHECK_FALSE(stage.Frozen());
    CHECK(stage.Generation() == base.TotalCount());
    CHECK(stage.SharesCategory(base, "item"));
    PrototypeRecord delta{};
    delta.numbers["price"] = 42.0;
    REQUIRE(stage.Patch("item", "test", delta));
    CHECK_FALSE(stage.SharesCategory(base, "item"));
    CHECK(stage.SharesCategory(base, "weapon"));
    CHECK(base.find("item", "test")->numbers.empty());
    const auto prior = stage;
    REQUIRE(stage.Remove("weapon", "test"));
    const auto bytes = stage.SerializeLiveMutations();
    REQUIRE(bytes);
    REQUIRE(stage.RestoreAll());
    CHECK(stage.SharesCategory(base, "item"));
    REQUIRE(stage.DeserializeLiveMutations(*bytes));
    CHECK(stage.find("weapon", "test") == nullptr);
    CHECK(prior.find("weapon", "test") == base.find("weapon", "test"));
    REQUIRE(stage.Restore("item", "test"));
    CHECK(stage.find("item", "test")->numbers.empty());
    CHECK(prior.find("item", "test")->numbers.at("price") == doctest::Approx(42.0));
}

TEST_CASE("luau_mod: live Stage-2 mutation, tombstones, delta persistence, per-mod VM isolation, and cross-VM OOM") {
    // 1. Live Stage-2 data.unfreeze/refreeze/mutate, re-entrant data.on_change, and delta serialization.
    {
        SimRuntime w;
        LuauHost luau{w, LuauQuotas{usize{16} * 1024 * 1024, 200'000u}};
        PrototypeDb base{};
        PrototypeRecord herb{};
        herb.category = "item";
        herb.id = "herb";
        herb.numbers["power"] = 50.0;
        PrototypeRecord tonic{};
        tonic.category = "item";
        tonic.id = "tonic";
        tonic.numbers["power"] = 150.0;
        base.Upsert(std::move(herb), "base");
        base.Upsert(std::move(tonic), "base");

        ModScriptSet m{};
        m.mod_id = "live";
        m.control_luau = R"luau(
            assert(data.is_frozen() == true and not pcall(function() data.patch("item","herb",{power=1}) end))
            local re = false
            data.on_change(function()
                if not re and data.get("item","herb").power == 100 then
                    re = true; data.mutate(function() data.patch("item","herb",{power=101}) end)
                end
            end)
        )luau";
        REQUIRE(
            (luau.RunStage1Data(base, std::array{m}).has_value() && luau.RunStage2Control(std::array{m}).has_value()));
        const auto tonic_id = luau.RegistryMap().FindNumericId("item", "tonic");
        REQUIRE(tonic_id.has_value());

        // Transactional rollback on error.
        CHECK_FALSE(luau.EvalModChunk("live", "fail",
                                      "data.mutate(function() data.patch('item','herb',{power=999}) error('rb') end)")
                        .has_value());
        CHECK((luau.Prototypes().Frozen() &&
               luau.Prototypes().find("item", "herb")->numbers.at("power") == doctest::Approx(50.0)));

        // Re-entrant on_change + tombstone + delta round-trip.
        REQUIRE(luau.EvalModChunk("live", "ok", R"luau(
            assert(data.mutate(function() data.patch("item","herb",{power=100}) data.remove("item","tonic") end))
            assert(data.get("item","herb").power == 101 and data.get("item","tonic") == nil)
        )luau")
                    .has_value());
        const auto delta = luau.SerializeLiveMutations();
        REQUIRE((delta && !delta->empty()));
        auto corrupt = *delta;
        corrupt.back() ^= core::byte{0xFF};
        CHECK_FALSE(luau.DeserializeLiveMutations(corrupt).has_value());

        SimRuntime w2;
        LuauHost luau2{w2, LuauQuotas{usize{16} * 1024 * 1024, 200'000u}};
        REQUIRE((luau2.RunStage1Data(base, std::array{m}).has_value() &&
                 luau2.RunStage2Control(std::array{m}).has_value()));
        REQUIRE(luau2.DeserializeLiveMutations(*delta).has_value());
        CHECK((luau2.Prototypes().find("item", "tonic") == nullptr &&
               luau2.Prototypes().find("item", "herb")->numbers.at("power") == doctest::Approx(101.0) &&
               luau2.RegistryMap().FindNumericId("item", "tonic") == tonic_id));
    }

    // 2. Per-mod sandboxed VMs strip getfenv/setfenv, isolate globals/memory, and recover from cross-VM OOM.
    {
        SimRuntime w;
        LuauQuotas quotas{};
        quotas.max_memory_bytes = usize{768} * 1024u;
        quotas.max_interrupt_ticks = 200'000u;
        LuauHost luau{w, quotas};

        ModScriptSet mod_a{};
        ModScriptSet mod_b{};
        mod_a.mod_id = "iso_a";
        mod_a.control_luau = R"luau(
            assert(getfenv == nil and setfenv == nil)
            leaked_global = 42; _G.secret = "a"
            local ballast = {}
            remote.add_interface("svc", {
                fill = function(n) for i=1,n do ballast[#ballast+1] = tostring(i)..string.rep("T",1000) end return #ballast end,
                clear = function() ballast = {} return true end,
                echo = function(t) return { v = t.v * 2 } end,
                ping = function(x) return x + 1 end,
            })
        )luau";
        mod_b.mod_id = "iso_b";
        mod_b.control_luau = R"luau(
            assert(getfenv == nil and setfenv == nil and leaked_global == nil and _G.secret == nil)
            assert(remote.call("svc", "echo", { v = 21 }).v == 42)
            assert(not pcall(function() remote.call("svc", "echo", { fn = function() end }) end))
        )luau";
        REQUIRE(luau.RunStage2Control(std::array{mod_a, mod_b}).has_value());
        CHECK(luau.MemoryUsed() == luau.ModMemoryUsed("iso_a") + luau.ModMemoryUsed("iso_b"));

        // Target OOM during cross-VM arg marshaling recovers cleanly without harming either VM.
        REQUIRE(luau.EvalModChunk("iso_b", "oom", R"luau(
            pcall(function() remote.call("svc", "fill", 500) end)
            local payload = {}
            for i = 1, 100 do payload[i] = tostring(i) .. string.rep("X", 1000) end
            local ok = pcall(function() return remote.call("svc", "echo", payload) end)
            assert(not ok)
        )luau")
                    .has_value());
        REQUIRE(luau.EvalModChunk("iso_b", "clr", "assert(remote.call('svc','clear') == true)").has_value());
        luau.CollectAllGarbage();
        REQUIRE(luau.EvalModChunk("iso_b", "alive", "assert(remote.call('svc','ping',99) == 100)").has_value());
    }
}

} // namespace
