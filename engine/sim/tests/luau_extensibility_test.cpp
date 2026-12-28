#include <engine/core/vfs/vfs.hpp>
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
    SimRuntime world;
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
    SimRuntime world;
    std::vector<Str> trace;
    world.Scheduler().RegisterSystem(
        SimPhase::Sim, "core_step"_id,
        [&](f64 dt) { trace.push_back("core:" + std::to_string(static_cast<i32>(dt * 100.0))); }, 50);
    world.Scheduler().RegisterSystem(SimPhase::Sim, "late_step"_id, [&](f64) { trace.emplace_back("late"); }, 100);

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

        // Successful reload without wrap or set_priority detaches wrap_a and resets late_step priority cleanly.
        REQUIRE(luau.ReloadMod("wrap_a", "saves.set('idle', '1')").has_value());
        trace.clear();
        world.Tick(0.1);
        REQUIRE(trace.size() == 4u);
        CHECK(trace[0] == "b_before");
        CHECK(trace[1] == "core:10");
        CHECK(trace[2] == "b_after");
        CHECK(trace[3] == "late");
    }

    // After LuauHost teardown, the trampoline invokes the base C++ system directly and native priority is restored.
    trace.clear();
    world.Tick(0.1);
    REQUIRE(trace.size() == 2u);
    CHECK(trace[0] == "core:10");
    CHECK(trace[1] == "late");
}

TEST_CASE("luau_extensibility: systems wrap rejects expired next callback") {
    SimRuntime world;
    u32 runs = 0;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "target"_id, [&](f64) { ++runs; });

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
    SimRuntime world;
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
    SimRuntime world;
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

TEST_CASE("luau_extensibility: RegisterHostFunction binds, enforces read-only, survives Reset, and unregisters") {
    SimRuntime world;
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

    REQUIRE(luau.EvalModChunk("host_fn_mod", "control.luau", R"luau(
        local sum, owner = mathx.add_and_tag(19, 23)
        assert(sum == 42 and owner == "host_fn_mod")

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

TEST_CASE("luau_extensibility: EmitScriptDocsMarkdown and EmitDts match implemented sandbox APIs") {
    SimRuntime world;
    const Str md = LuauHost::EmitScriptDocsMarkdown(world, "Test SDK");
    CHECK(md.find("# Test SDK scripting reference") != Str::npos);
    CHECK(md.find("## Simulation phases") != Str::npos);
    CHECK(md.find("## Rule stages") != Str::npos);
    CHECK(md.find("## Sandbox globals") != Str::npos);
    CHECK(md.find("| `data` |") != Str::npos);
    CHECK(md.find("| `events` |") != Str::npos);
    CHECK(md.find("| `rules` |") != Str::npos);
    CHECK(md.find("| `systems` |") != Str::npos);
    CHECK(md.find("| `saves` |") != Str::npos);
    CHECK(md.find("| `script` |") == Str::npos);
    CHECK(md.find("| `remote` |") == Str::npos);

    const Str dts = LuauHost::EmitDts(world, "Test SDK");
    REQUIRE(LuauHost::ValidateLuauSyntax(dts).has_value());
    CHECK(dts.find("export type DataApi = {") != Str::npos);
    CHECK(dts.find("export type SystemsApi = {") != Str::npos);
    CHECK(dts.find("raw: PrototypeRawMap") == Str::npos);
    CHECK(dts.find("ScriptApi") == Str::npos);
    CHECK(dts.find("RemoteApi") == Str::npos);
    CHECK(dts.find("SettingsApi") == Str::npos);
    CHECK(dts.find("StorageMap") == Str::npos);
    CHECK(dts.find("GameApi") == Str::npos);
}

TEST_CASE("luau_extensibility: Stage 1 supports safe require, host functions, nested prototypes, rebuild, and freeze") {
    SimRuntime world;
    LuauHost luau{world};

    luau.RegisterHostFunction("pack_math", "scale",
                              [](StrView, Span<const LuauScalar> args) -> Expected<std::vector<LuauScalar>, Str> {
                                  if (args.size() < 2u) return std::unexpected(Str{"need two numbers"});
                                  const auto* a = std::get_if<f64>(args.data());
                                  const auto* b = std::get_if<f64>(&args[1]);
                                  if (a == nullptr || b == nullptr) return std::unexpected(Str{"args must be numbers"});
                                  return std::vector<LuauScalar>{*a * *b};
                              });

    const auto to_bytes = [](StrView text) {
        const auto span = std::as_bytes(std::span(text.data(), text.size()));
        return std::vector<core::byte>(span.begin(), span.end());
    };
    auto pack_a_mount = io::MakeMemoryMount({
        {"scripts/helpers/loot.luau",
         to_bytes("return { make_drop = function(id, rate) return { id = id, rate = rate } end }")},
        {"scripts/helpers/locale.luau",
         to_bytes("return { en = { greeting = 'Hello!' }, es = { greeting = 'Hola!' } }")},
    });
    REQUIRE(pack_a_mount.has_value());
    luau.SetModMount("pack_a", *pack_a_mount);

    ModScriptSet mod_a{};
    mod_a.mod_id = "pack_a";
    mod_a.data_luau = R"luau(
        local loot = require("helpers.loot")
        local locale = require("helpers/locale")
        -- Traversal and escaping paths remain blocked in Stage 1.
        local ok_parent = pcall(function() require("../secret") end)
        assert(not ok_parent)
        local ok_dot = pcall(function() require("./helpers/loot") end)
        assert(not ok_dot)

        local scaled_rate = pack_math.scale(25, 2)
        data.extend({
            {
                type = "encounter",
                id = "slime_pack",
                xp = 12,
                dialogue = { "Goo!", "Squish!" },
                drops = { loot.make_drop("herb", scaled_rate), loot.make_drop("tonic", 10) },
                locale = locale,
            },
        })
    )luau";
    mod_a.data_updates_luau = R"luau(
        local rec = data.get("encounter", "slime_pack")
        assert(rec ~= nil)
        assert(rec.dialogue[1] == "Goo!" and rec.dialogue[2] == "Squish!")
        assert(rec.drops[1].id == "herb" and rec.drops[1].rate == 50)
        assert(rec.locale.en.greeting == "Hello!" and rec.locale.es.greeting == "Hola!")
        -- Mutating the returned nested copy does not corrupt stored prototype data.
        rec.drops[1].rate = 999
        local fresh = data.get("encounter", "slime_pack")
        assert(fresh ~= nil and fresh.drops[1].rate == 50)

        assert(data.patch("encounter", "slime_pack", {
            dialogue = { "Goo!", "Squish!", "Pop!" },
        }) == true)
    )luau";
    mod_a.control_luau = R"luau(
        local ok_extend = pcall(function()
            data.extend({ { type = "encounter", id = "late_illegal" } })
        end)
        assert(not ok_extend, "data.extend must fail once frozen for Stage 2")
        events.subscribe("probe_frozen", function()
            local ok_cb = pcall(function()
                data.patch("encounter", "slime_pack", { xp = 99 })
            end)
            assert(not ok_cb, "data.patch must remain frozen during runtime callbacks")
            saves.set("frozen_ok", "yes")
        end)
    )luau";

    ModScriptSet mod_b{};
    mod_b.mod_id = "pack_b";
    mod_b.data_luau = R"luau(
        data.extend({ { type = "item", id = "removable_item", cost = 5 } })
    )luau";

    const std::vector<ModScriptSet> both{mod_a, mod_b};
    auto s1 = luau.RunStage1Data(both);
    REQUIRE_MESSAGE(s1.has_value(), (s1 ? "" : s1.error().message.c_str()));
    CHECK(luau.Prototypes().Frozen());
    CHECK(luau.Prototypes().find("item", "removable_item") != nullptr);

    const PrototypeRecord* enc = luau.Prototypes().find("encounter", "slime_pack");
    REQUIRE(enc != nullptr);
    const PrototypeNode* dialogue = enc->FindNested("dialogue");
    REQUIRE(dialogue != nullptr);
    REQUIRE(dialogue->kind == PrototypeNodeKind::Array);
    const auto lines = enc->tree.ArrayItems(*dialogue);
    REQUIRE(lines.size() == 3u);
    CHECK(enc->tree.NodeString(*enc->tree.NodeAt(lines[2])) == "Pop!");

    const Opt<u32> drops_idx = enc->FindNestedIndex("drops");
    REQUIRE(drops_idx.has_value());
    const auto drop_items = enc->tree.ArrayItems(*enc->tree.NodeAt(*drops_idx));
    REQUIRE(drop_items.size() == 2u);
    const PrototypeNode* first_rate = enc->tree.FindField(drop_items[0], "rate");
    REQUIRE(first_rate != nullptr);
    CHECK(first_rate->number_value == doctest::Approx(50.0));

    // Stage 2 control sees frozen prototypes both at load time and during runtime callbacks.
    REQUIRE(luau.RunStage2Control(both).has_value());
    world.Events().Enqueue(LuauNamedEvent{"probe_frozen"_id, 0.0});
    world.Events().Flush();
    REQUIRE(luau.EvalModChunk("pack_a", "chk", "assert(saves.get('frozen_ok') == 'yes')").has_value());

    // Failing Stage 1 rolls back cleanly, preserving previous prototypes intact.
    ModScriptSet broken = mod_a;
    broken.data_final_fixes_luau = "error('stage1 boom')";
    const std::vector<ModScriptSet> broken_list{broken};
    CHECK_FALSE(luau.RunStage1Data(broken_list).has_value());
    CHECK(luau.Prototypes().find("item", "removable_item") != nullptr);
    CHECK(luau.Prototypes().Frozen());

    // Rebuilding Stage 1 without pack_b starts fresh and cleanly removes pack_b's prototypes.
    const std::vector<ModScriptSet> only_a{mod_a};
    auto rebuilt = luau.RunStage1Data(only_a);
    REQUIRE_MESSAGE(rebuilt.has_value(), (rebuilt ? "" : rebuilt.error().message.c_str()));
    CHECK(luau.Prototypes().Frozen());
    CHECK(luau.Prototypes().find("encounter", "slime_pack") != nullptr);
    CHECK(luau.Prototypes().find("item", "removable_item") == nullptr);
}

TEST_CASE("luau_extensibility: systems.replace and systems.wrap compose and set_priority resets on reload") {
    SimRuntime world;
    std::vector<Str> trace;
    world.Scheduler().RegisterSystem(SimPhase::Sim, "alpha"_id, [&](f64) { trace.emplace_back("native_alpha"); }, 50);
    world.Scheduler().RegisterSystem(SimPhase::Sim, "beta"_id, [&](f64) { trace.emplace_back("native_beta"); }, 100);

    LuauHost luau{world};
    luau.RegisterHostFunction("probe", "mark",
                              [&](StrView, Span<const LuauScalar> args) -> Expected<std::vector<LuauScalar>, Str> {
                                  if (!args.empty()) {
                                      if (const auto* s = std::get_if<Str>(args.data())) trace.push_back(*s);
                                  }
                                  return std::vector<LuauScalar>{};
                              });

    // Replace first, then wrap: wrapper must run around the active replacement instead of being bypassed.
    REQUIRE(luau.EvalModChunk("rep_mod", "control.luau", R"luau(
        assert(systems.replace("alpha", function(dt)
            probe.mark("rep_alpha")
        end) == true)
        assert(systems.set_priority("beta", 10) == true)
    )luau")
                .has_value());
    REQUIRE(luau.EvalModChunk("wrap_mod", "control.luau", R"luau(
        assert(systems.wrap("alpha", function(dt, next_fn)
            probe.mark("wrap_before")
            next_fn(dt)
            probe.mark("wrap_after")
        end) == true)
        assert(systems.set_priority("beta", 20) == true)
    )luau")
                .has_value());

    world.Tick(1.0 / 60.0);
    REQUIRE(trace.size() == 4u);
    CHECK(trace[0] == "native_beta");
    CHECK(trace[1] == "wrap_before");
    CHECK(trace[2] == "rep_alpha");
    CHECK(trace[3] == "wrap_after");
    CHECK(world.Scheduler().Priority("beta"_id) == 20);

    // Reloading rep_mod without replace or set_priority falls back to native_alpha wrapped by wrap_mod,
    // while wrap_mod's priority (20) still applies to beta.
    REQUIRE(luau.ReloadMod("rep_mod", "saves.set('idle', '1')").has_value());
    trace.clear();
    world.Tick(1.0 / 60.0);
    REQUIRE(trace.size() == 4u);
    CHECK(trace[0] == "native_beta");
    CHECK(trace[1] == "wrap_before");
    CHECK(trace[2] == "native_alpha");
    CHECK(trace[3] == "wrap_after");
    CHECK(world.Scheduler().Priority("beta"_id) == 20);

    // Now replace AFTER wrap is already installed: wrapper must re-bind around the new replacement.
    REQUIRE(luau.ReloadMod("rep_mod", R"luau(
        assert(systems.replace("alpha", function(dt)
            probe.mark("rep_alpha_v2")
        end) == true)
    )luau")
                .has_value());
    trace.clear();
    world.Tick(1.0 / 60.0);
    REQUIRE(trace.size() == 4u);
    CHECK(trace[0] == "native_beta");
    CHECK(trace[1] == "wrap_before");
    CHECK(trace[2] == "rep_alpha_v2");
    CHECK(trace[3] == "wrap_after");

    // Reloading wrap_mod without wrap or set_priority removes wrap and restores beta's native priority (100).
    REQUIRE(luau.ReloadMod("wrap_mod", "saves.set('idle', '1')").has_value());
    CHECK(world.Scheduler().Priority("beta"_id) == 100);
    trace.clear();
    world.Tick(1.0 / 60.0);
    REQUIRE(trace.size() == 2u);
    CHECK(trace[0] == "rep_alpha_v2");
    CHECK(trace[1] == "native_beta");

    // Reset restores both native_alpha and native priority cleanly.
    luau.Reset();
    CHECK(world.Scheduler().Priority("beta"_id) == 100);
    trace.clear();
    world.Tick(1.0 / 60.0);
    REQUIRE(trace.size() == 2u);
    CHECK(trace[0] == "native_alpha");
    CHECK(trace[1] == "native_beta");
}

} // namespace
