#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/identity.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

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
    CHECK(md.find("| `settings` |") != Str::npos);
    CHECK(md.find("| `util` |") != Str::npos);
    CHECK(md.find("| `script` |") != Str::npos);
    CHECK(md.find("| `remote` |") != Str::npos);
    CHECK(md.find("| `commands` |") != Str::npos);
    CHECK(md.find("| `storage` |") != Str::npos);
    CHECK(md.find("| `gui` |") != Str::npos);
    CHECK(md.find("| `events` |") != Str::npos);
    CHECK(md.find("| `rules` |") != Str::npos);
    CHECK(md.find("| `systems` |") != Str::npos);
    CHECK(md.find("| `saves` |") != Str::npos);

    const Str dts = LuauHost::EmitDts(world, "Test SDK");
    REQUIRE(LuauHost::ValidateLuauSyntax(dts).has_value());
    CHECK(dts.find("Luau 0.751") != Str::npos);
    CHECK(dts.find("export type DataApi = {") != Str::npos);
    CHECK(dts.find("read raw: PrototypeRawMap") != Str::npos);
    CHECK(dts.find("export type SettingsApi = {") != Str::npos);
    CHECK(dts.find("export type UtilApi = {") != Str::npos);
    CHECK(dts.find("export type ScriptApi = {") != Str::npos);
    CHECK(dts.find("export type RemoteApi = {") != Str::npos);
    CHECK(dts.find("export type CommandsApi = {") != Str::npos);
    CHECK(dts.find("export type StorageTable =") != Str::npos);
    CHECK(dts.find("export type GuiApi = {") != Str::npos);
    CHECK(dts.find("export type SystemsApi = {") != Str::npos);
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

TEST_CASE("luau_extensibility: Stage 0 settings forbid reads, freeze startup, and isolate runtime-per-user") {
    SimRuntime world;
    LuauHost luau{world};

    // Reading settings during Stage 0 must fail cleanly.
    ModScriptSet bad_stage0{};
    bad_stage0.mod_id = "bad_s0";
    bad_stage0.settings_luau = R"luau(
        local _ = settings.startup
    )luau";
    auto bad_res = luau.RunStage0Settings(Span<const ModScriptSet>{&bad_stage0, 1u});
    REQUIRE_FALSE(bad_res.has_value());
    CHECK(bad_res.error().message.contains("Stage 0"));

    ModScriptSet mod_a{};
    mod_a.mod_id = "pack_a";
    mod_a.version = "1.0.0";
    mod_a.settings_luau = R"luau(
        data.extend({
            { type = "bool-setting", id = "hard_mode", scope = "startup", default_value = false, order = "a" },
            { type = "int-setting", id = "xp_mult", scope = "startup", default_value = 2, min_value = 1, max_value = 10, order = "b" },
            { type = "double-setting", id = "drop_rate", scope = "runtime-global", default_value = 1.0, min_value = 0.5, max_value = 5.0, order = "c" },
            { type = "string-setting", id = "hud_theme", scope = "runtime-per-user", default_value = "amber", allowed_values = { "amber", "slate" }, order = "d" },
        })
    )luau";
    mod_a.settings_updates_luau = R"luau(
        assert(data.patch("int-setting", "xp_mult", { default_value = 3 }) == true)
    )luau";
    mod_a.settings_final_fixes_luau = R"luau(
        local rec = data.get("int-setting", "xp_mult")
        assert(rec ~= nil and rec.default_value == 3)
    )luau";
    mod_a.data_luau = R"luau(
        assert(settings.startup["hard_mode"].value == true)
        assert(settings.startup["xp_mult"].value == 5)
        -- Stage 1 must not read runtime-global or runtime-per-user settings or mutate startup.
        local ok_global = pcall(function() return settings.global end)
        assert(not ok_global)
        local ok_user = pcall(function() return settings.player end)
        assert(not ok_user)
        local ok_mut = pcall(function() settings.startup["xp_mult"].value = 99 end)
        assert(not ok_mut)

        data.extend({
            { type = "rule_cfg", id = "difficulty", mult = settings.startup["xp_mult"].value, hard = settings.startup["hard_mode"].value },
        })
    )luau";
    mod_a.control_luau = R"luau(
        assert(settings.startup["hard_mode"].value == true)
        assert(settings.global["drop_rate"].value == 2.5)
        local ok_user = pcall(function() return settings.player end)
        assert(not ok_user)
        local ok_per_user = pcall(function() return settings.per_user end)
        assert(not ok_per_user)
        commands.add_command("read_drop", "read drop_rate", function()
            return tostring(settings.global["drop_rate"].value)
        end)
    )luau";

    ModSettingValues overrides;
    overrides["hard_mode"] = true;
    overrides["xp_mult"] = i64{5};
    overrides["drop_rate"] = 2.5;
    overrides["hud_theme"] = Str{"slate"};

    PrototypeDb base{};
    const std::array<ModScriptSet, 1> mods{mod_a};
    auto res = luau.RunAllStagesAtomic(base, mods, overrides);
    REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().message.c_str()));

    CHECK(luau.Settings().startup_frozen);
    REQUIRE(luau.Settings().FindStartup("xp_mult") != nullptr);
    CHECK(std::get<i64>(*luau.Settings().FindStartup("xp_mult")) == 5);
    REQUIRE(luau.Settings().FindRuntimePerUser("hud_theme") != nullptr);
    CHECK(std::get<Str>(*luau.Settings().FindRuntimePerUser("hud_theme")) == "slate");
    const auto* cfg = luau.Prototypes().find("rule_cfg", "difficulty");
    REQUIRE(cfg != nullptr);
    CHECK(cfg->numbers.at("mult") == doctest::Approx(5.0));
    CHECK(cfg->flags.at("hard"));

    // Mutating runtime-per-user MUST NOT change SimulationIdentity.
    const SimulationIdentity id_before = luau.Identity();
    CHECK_FALSE(id_before.IsZero());
    REQUIRE(luau.SetRuntimePerUserSetting("hud_theme", Str{"amber"}).has_value());
    CHECK(luau.Identity() == id_before);
    CHECK_FALSE(luau.SetRuntimePerUserSetting("hud_theme", Str{"invalid_theme"}).has_value());

    // Mutating runtime-global MUST update SimulationIdentity and be visible in control scripts.
    REQUIRE(luau.SetRuntimeGlobalSetting("drop_rate", 4.0).has_value());
    CHECK(luau.Identity() != id_before);
    auto cmd_out = luau.ExecuteCommand("read_drop");
    REQUIRE(cmd_out.has_value());
    CHECK(*cmd_out == "4");
}

TEST_CASE("luau_extensibility: Stage 1 base seed, data.raw, util.deepcopy, deep-merge, collisions, registry, and "
          "atomic rollback") {
    SimRuntime world;
    LuauHost luau{world};

    // Seed base defaults before Stage 1 runs.
    PrototypeDb base{};
    PrototypeRecord base_sword{};
    base_sword.category = "weapon";
    base_sword.id = "steel_blade";
    base_sword.numbers["power"] = 20.0;
    base_sword.strings["rarity"] = "common";
    {
        PrototypeTree& t = base_sword.tree;
        u32 atk_off = 0u;
        u32 atk_len = 0u;
        u32 crit_off = 0u;
        u32 crit_len = 0u;
        t.AppendString("atk", atk_off, atk_len);
        t.AppendString("crit", crit_off, crit_len);
        t.nodes.push_back(PrototypeNode{.kind = PrototypeNodeKind::Number, .number_value = 10.0});
        t.nodes.push_back(PrototypeNode{.kind = PrototypeNodeKind::Number, .number_value = 5.0});
        t.table_entries.push_back(PrototypeTableEntry{atk_off, atk_len, 0u});
        t.table_entries.push_back(PrototypeTableEntry{crit_off, crit_len, 1u});
        t.nodes.push_back(PrototypeNode{.kind = PrototypeNodeKind::Table, .child_offset = 0u, .child_count = 2u});
        base_sword.nested["stats"] = 2u;
    }
    base.Upsert(std::move(base_sword), "base");

    ModScriptSet mod_a{};
    mod_a.mod_id = "pack_a";
    mod_a.version = "1.0.0";
    mod_a.data_luau = R"luau(
        -- data.raw exposes seeded base defaults as read/clone views.
        local sword = data.raw.weapon.steel_blade
        assert(sword ~= nil and sword.power == 20 and sword.stats.atk == 10 and sword.stats.crit == 5)
        -- util.deepcopy creates an independent clone (including nested tables).
        local clone = util.deepcopy(sword)
        clone.id = "mythril_blade"
        clone.power = 55
        clone.stats.atk = 35
        data.extend({ clone })

        -- data.raw is read-only.
        local ok_ro = pcall(function() data.raw.weapon = {} end)
        assert(not ok_ro)

        -- Iterating data.raw sees categories.
        local seen_weapon = false
        for cat, items in data.raw do
            if cat == "weapon" and items.mythril_blade ~= nil then
                seen_weapon = true
            end
        end
        assert(seen_weapon)
    )luau";
    mod_a.data_updates_luau = R"luau(
        -- Recursive data.patch deep-merge preserves sibling nested keys (crit = 5) while updating atk.
        assert(data.patch("weapon", "steel_blade", { stats = { atk = 25, bonus = 3 } }) == true)
    )luau";
    mod_a.data_final_fixes_luau = R"luau(
        local s = data.get("weapon", "steel_blade")
        assert(s ~= nil and s.stats.atk == 25 and s.stats.crit == 5 and s.stats.bonus == 3)
        -- Overwriting an existing prototype logs a collision diagnostic.
        data.extend({ { type = "weapon", id = "mythril_blade", power = 60 } })
    )luau";
    mod_a.control_luau = R"luau(
        assert(data.numeric_id("weapon", "steel_blade") ~= nil)
        assert(data.numeric_id("weapon", "mythril_blade") ~= nil)
        commands.add_command("ver", "version", function() return "v1" end)
        gui.add(gui.root("top"), { type = "label", caption = "v1_hud" })
    )luau";

    const std::array<ModScriptSet, 1> mods_v1{mod_a};
    auto r1 = luau.RunAllStagesAtomic(base, mods_v1);
    REQUIRE_MESSAGE(r1.has_value(), (r1 ? "" : r1.error().message.c_str()));

    REQUIRE(luau.Prototypes().Collisions().size() == 1u);
    CHECK(luau.Prototypes().Collisions()[0].category == "weapon");
    CHECK(luau.Prototypes().Collisions()[0].id == "mythril_blade");
    CHECK(luau.Prototypes().Collisions()[0].previous_owner == "pack_a");

    const Opt<u32> steel_id = luau.RegistryMap().FindNumericId("weapon", "steel_blade");
    const Opt<u32> mythril_id = luau.RegistryMap().FindNumericId("weapon", "mythril_blade");
    REQUIRE(steel_id.has_value());
    REQUIRE(mythril_id.has_value());
    CHECK(*steel_id != *mythril_id);
    const SimulationIdentity v1_identity = luau.Identity();

    // Failing in Stage 2 Control MUST leave ALL v1 state (prototypes, settings, registry, identity, commands, GUI) 100%
    // untouched!
    ModScriptSet broken_v2 = mod_a;
    broken_v2.version = "2.0.0";
    broken_v2.data_final_fixes_luau = R"luau(
        data.extend({ { type = "weapon", id = "phantom_blade", power = 999 } })
    )luau";
    broken_v2.control_luau = R"luau(
        commands.add_command("ver", "version", function() return "v2_BROKEN" end)
        gui.add(gui.root("top"), { type = "label", caption = "BROKEN_HUD" })
        error("stage2 boom")
    )luau";
    const std::array<ModScriptSet, 1> mods_broken{broken_v2};
    auto r_fail = luau.RunAllStagesAtomic(base, mods_broken);
    REQUIRE_FALSE(r_fail.has_value());
    CHECK(luau.Prototypes().find("weapon", "phantom_blade") == nullptr);
    CHECK(luau.Identity() == v1_identity);
    CHECK(luau.RegistryMap().FindNumericId("weapon", "phantom_blade") == std::nullopt);
    CHECK(luau.ExecuteCommand("ver").value_or("") == "v1");
    REQUIRE(luau.GuiTree().OwnedNodeCount("pack_a") == 1u);
    CHECK(luau.GuiTree().OwnedNodes("pack_a")[0]->caption == "v1_hud");

    // Removing pack_a preserves its tombstoned numeric IDs; re-adding restores the exact same numeric IDs!
    const std::vector<ModScriptSet> empty_mods{};
    REQUIRE(luau.RunAllStagesAtomic(base, empty_mods).has_value());
    CHECK(luau.GuiTree().OwnedNodeCount("pack_a") == 0u);
    CHECK(luau.RegistryMap().FindNumericId("weapon", "mythril_blade") == mythril_id);
    CHECK_FALSE(luau.RegistryMap().IsActive("weapon", "mythril_blade"));
    CHECK(luau.RegistryMap().IsActive("weapon", "steel_blade"));

    REQUIRE(luau.RunAllStagesAtomic(base, mods_v1).has_value());
    CHECK(luau.RegistryMap().FindNumericId("weapon", "mythril_blade") == mythril_id);
    CHECK(luau.RegistryMap().IsActive("weapon", "mythril_blade"));
}

TEST_CASE("luau_extensibility: Stage 2 script lifecycle hooks (on_init, read-only on_load, on_configuration_changed, "
          "on_nth_tick)") {
    SimRuntime world;
    LuauHost luau{world};

    ModScriptSet mod{};
    mod.mod_id = "life_mod";
    mod.version = "1.0.0";
    mod.control_luau = R"luau(
        local runtime_cache = 0
        script.on_init(function()
            storage.initialized = true
            storage.nested = { count = 7 }
        end)
        script.on_load(function()
            -- Reading storage is allowed in on_load.
            runtime_cache = storage.nested.count
            -- Mutations during on_load MUST be blocked!
            local ok_storage = pcall(function() storage.initialized = false end)
            assert(not ok_storage, "storage mutation must fail in on_load")
            local ok_nested = pcall(function() storage.nested.count = 99 end)
            assert(not ok_nested, "nested storage mutation must fail in on_load")
            local ok_saves = pcall(function() saves.set("bad", "1") end)
            assert(not ok_saves, "saves.set must fail in on_load")
            local ok_ev = pcall(function() events.emit("bad", 1) end)
            assert(not ok_ev, "events.emit must fail in on_load")
            local ok_gui = pcall(function() gui.add(gui.root("top"), { type = "label" }) end)
            assert(not ok_gui, "gui.add must fail in on_load")
        end)
        script.on_configuration_changed(function(ev)
            local ch = ev.mod_changes["life_mod"]
            if ch ~= nil then
                storage.migration = (ch.old_version or "none") .. "->" .. (ch.new_version or "none")
            end
            storage.startup_changed = ev.mod_startup_settings_changed
        end)
        script.on_nth_tick(3, function(ev)
            storage.nth_hits = (storage.nth_hits or 0) + 1
            storage.last_tick = ev.tick
        end)
        commands.add_command("probe", "probe state", function()
            return tostring(runtime_cache) .. ":" .. tostring(storage.nth_hits or 0) .. ":" .. tostring(storage.last_tick or 0) .. ":" .. tostring(storage.migration or "")
        end)
    )luau";

    PrototypeDb base{};
    const std::array<ModScriptSet, 1> v1{mod};
    REQUIRE(luau.RunAllStagesAtomic(base, v1).has_value());
    REQUIRE(luau.DispatchOnInit().has_value());
    REQUIRE(luau.DispatchOnLoad().has_value());

    // Advance 7 ticks: on_nth_tick(3) fires on ticks 3 and 6 (2 hits, last_tick = 6).
    for (int i = 0; i < 7; ++i) world.Tick(1.0 / 60.0);
    CHECK(luau.CurrentTick() == 7u);

    // Dispatch configuration changed event with version upgrade diff.
    ConfigurationChangeData diff{};
    diff.mod_changes.push_back(ModChangeEntry{"life_mod", Str{"1.0.0"}, Str{"1.1.0"}});
    diff.startup_settings_changed = true;
    REQUIRE(luau.DispatchOnConfigurationChanged(diff).has_value());

    auto probe = luau.ExecuteCommand("probe");
    REQUIRE(probe.has_value());
    CHECK(*probe == "7:2:6:1.0.0->1.1.0");
}

TEST_CASE("luau_extensibility: bounded versioned storage codec and backwards-compatible legacy KV decode") {
    SimRuntime world;
    // 1. Seed a legacy flat KV blob directly in SimRuntime::ModSaves().
    const Str legacy_blob = "3:key5:value\n";
    world.ModSaves().Set("legacy_mod", std::as_bytes(std::span(legacy_blob)));

    {
        LuauHost luau{world};
        REQUIRE(luau.EvalModChunk("legacy_mod", "read_legacy", R"luau(
            assert(saves.get("key") == "value")
            assert(storage.key == "value")
            -- Upgrade to structured storage with nested tables, arrays, bools, and numbers.
            storage.stats = { hp = 120, mp = 45.5, alive = true }
            storage.bag = { "herb", "tonic", "elixir" }
        )luau")
                    .has_value());
        REQUIRE(luau.TryPersistModSaves().has_value());
    }

    // 2. Round-trip into a brand new LuauHost sharing world.ModSaves().
    {
        LuauHost luau2{world};
        REQUIRE(luau2
                    .EvalModChunk("legacy_mod", "verify_roundtrip", R"luau(
            assert(saves.get("key") == "value")
            assert(storage.key == "value")
            assert(storage.stats.hp == 120 and storage.stats.mp == 45.5 and storage.stats.alive == true)
            assert(#storage.bag == 3 and storage.bag[1] == "herb" and storage.bag[3] == "elixir")
        )luau")
                    .has_value());
    }

    // 3. Enforce depth <= 16, nodes <= 4096, bytes <= 256 KiB, and reject functions/cycles.
    {
        LuauHost luau3{world};
        REQUIRE(luau3
                    .EvalModChunk("deep_mod", "deep", R"luau(
            local cur = storage
            for i = 1, 20 do
                cur.next = {}
                cur = cur.next
            end
        )luau")
                    .has_value());
        auto deep_err = luau3.SerializeModStorage("deep_mod");
        REQUIRE_FALSE(deep_err.has_value());
        CHECK(deep_err.error().message.contains("depth"));

        REQUIRE(luau3
                    .EvalModChunk("big_mod", "big", R"luau(
            storage.blob = string.rep("x", 300000)
        )luau")
                    .has_value());
        auto size_err = luau3.SerializeModStorage("big_mod");
        REQUIRE_FALSE(size_err.has_value());
        CHECK(size_err.error().message.contains("256 KiB"));

        REQUIRE(luau3
                    .EvalModChunk("fn_mod", "fn", R"luau(
            storage.bad = function() return 1 end
        )luau")
                    .has_value());
        auto fn_err = luau3.SerializeModStorage("fn_mod");
        REQUIRE_FALSE(fn_err.has_value());
    }
}

TEST_CASE("luau_extensibility: remote RPC allowlist, marshaling isolation, recursion depth <= 8, and deterministic "
          "math.random") {
    SimRuntime world;
    LuauHost luau{world, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};

    REQUIRE(luau.EvalModChunk("provider", "control.luau", R"luau(
        remote.add_interface("calc", {
            add_and_tag = function(tbl, delta)
                tbl.value = tbl.value + delta
                return { total = tbl.value, ok = true }
            end,
            recurse = function(n)
                if n <= 0 then return 0 end
                return 1 + remote.call("calc", "recurse", n - 1)
            end,
            spin = function()
                while true do end
            end,
        })
    )luau")
                .has_value());

    REQUIRE(luau.EvalModChunk("caller", "control.luau", R"luau(
        local ifaces = remote.interfaces()
        assert(ifaces.calc ~= nil and ifaces.calc.add_and_tag == true)

        -- Table marshaling clones inputs so provider mutations do not leak back to caller.
        local payload = { value = 10 }
        local res = remote.call("calc", "add_and_tag", payload, 5)
        assert(res.total == 15 and res.ok == true)
        assert(payload.value == 10, "remote.call must marshal table copies")

        -- Non-allowlisted method and function args must be rejected.
        assert(not pcall(function() remote.call("calc", "hidden_method") end))
        assert(not pcall(function() remote.call("calc", "add_and_tag", function() end, 1) end))

        -- Recursion depth <= 8 succeeds for depth 8 and fails for depth 9.
        assert(remote.call("calc", "recurse", 7) == 7)
        local ok_deep = pcall(function() remote.call("calc", "recurse", 9) end)
        assert(not ok_deep, "remote.call recursion depth > 8 must fail")

        -- Cross-mod remove_interface is denied.
        assert(remote.remove_interface("calc") == false)
    )luau")
                .has_value());

    // Instruction quota is enforced across remote.call and terminates the caller chunk cleanly.
    auto spin_res = luau.EvalModChunk("caller", "spin_check.luau", R"luau(
        remote.call("calc", "spin")
    )luau");
    REQUIRE_FALSE(spin_res.has_value());
    CHECK(spin_res.error().message.contains("quota"));
    // Host remains healthy after quota termination.
    REQUIRE(luau.EvalModChunk("caller", "after_spin.luau", R"luau(
        assert(remote.call("calc", "recurse", 2) == 2)
    )luau")
                .has_value());

    // Deterministic math.random & blocked math.randomseed/os/io.
    SimRuntime w1;
    SimRuntime w2;
    LuauHost h1{w1};
    LuauHost h2{w2};
    h1.SeedRng(123456789ULL);
    h2.SeedRng(123456789ULL);
    constexpr StrView kRngScript = R"luau(
        assert(os == nil and io == nil and math.randomseed == nil)
        local out = {}
        for i = 1, 8 do
            table.insert(out, tostring(math.random(1, 10000)))
        end
        table.insert(out, tostring(math.random()))
        saves.set("seq", table.concat(out, ","))
    )luau";
    REQUIRE(h1.EvalModChunk("rng", "rng.luau", kRngScript).has_value());
    REQUIRE(h2.EvalModChunk("rng", "rng.luau", kRngScript).has_value());
    REQUIRE(w1.ModSaves().get("rng").has_value());
    REQUIRE(w2.ModSaves().get("rng").has_value());
    CHECK(std::ranges::equal(*w1.ModSaves().get("rng"), *w2.ModSaves().get("rng")));
}

TEST_CASE("luau_extensibility: pure-data ModGuiTree, generation-checked events, and auto-teardown on reload") {
    SimRuntime world;
    LuauHost luau{world};

    const Str v1 = R"luau(
        local top = gui.root("top")
        local frame = gui.add(top, { type = "frame", name = "hud", caption = "Panel" })
        local flow = gui.add(frame, { type = "flow", horizontal = true })
        local lbl = gui.add(flow, { type = "label", caption = "Ready" })
        local btn = gui.add(flow, { type = "button", name = "go", caption = "Go" })
        local sld = gui.add(flow, { type = "slider", value = 0.5, min_value = 0, max_value = 1 })
        local bar = gui.add(flow, { type = "progress_bar", value = 0.25 })
        local tbl = gui.add(frame, { type = "table", column_count = 3 })
        local scr = gui.add(frame, { type = "scroll_pane" })
        assert(gui.set(lbl, { caption = "Updated" }) == true)
        assert(gui.destroy(scr) == true)
        gui.on_click(function(ev)
            saves.set("clicked", tostring(ev.node_id) .. "@gen" .. tostring(ev.reload_generation))
        end)
        gui.on_value_changed(function(ev)
            saves.set("slider", tostring(ev.value))
        end)
        saves.set("btn_id", tostring(btn))
        saves.set("sld_id", tostring(sld))
        saves.set("bar_id", tostring(bar))
        saves.set("tbl_id", tostring(tbl))
    )luau";

    REQUIRE(luau.EvalModChunk("gui_mod", "control.luau", v1).has_value());
    CHECK(luau.GuiTree().OwnedNodeCount("gui_mod") == 7u);
    const auto nodes_v1 = luau.GuiTree().OwnedNodes("gui_mod");
    u64 btn_id = 0u;
    u64 sld_id = 0u;
    for (const ModGuiNode* n : nodes_v1) {
        if (n->type == ModGuiNodeType::Button) btn_id = n->id;
        if (n->type == ModGuiNodeType::Slider) sld_id = n->id;
        CHECK(n->reload_generation == 0u);
    }
    REQUIRE(btn_id != 0u);
    REQUIRE(sld_id != 0u);

    auto click_ok = luau.DispatchGuiEvent(ModGuiEvent{btn_id, "gui_mod", 0u, ModGuiEventKind::Click, 0.0, ""});
    REQUIRE(click_ok.has_value());
    CHECK(*click_ok == true);
    auto val_ok = luau.DispatchGuiEvent(ModGuiEvent{sld_id, "gui_mod", 0u, ModGuiEventKind::ValueChanged, 0.75, ""});
    REQUIRE(val_ok.has_value());
    CHECK(*val_ok == true);
    REQUIRE(luau.EvalModChunk("gui_mod", "chk1", "assert(saves.get('slider') == '0.75')").has_value());

    // Failed reload rolls back GUI tree cleanly.
    CHECK_FALSE(
        luau.ReloadMod("gui_mod", "gui.add(gui.root('top'), { type = 'label' }); error('gui boom')").has_value());
    CHECK(luau.GuiTree().OwnedNodeCount("gui_mod") == 7u);
    CHECK(luau.GuiTree().Find(btn_id) != nullptr);

    // Successful reload auto-tears down old nodes and bumps reload_generation to 1.
    REQUIRE(luau.ReloadMod("gui_mod", R"luau(
        local btn2 = gui.add(gui.root("center"), { type = "button", caption = "New" })
        gui.on_click(function(ev)
            saves.set("clicked_v2", tostring(ev.node_id) .. "@gen" .. tostring(ev.reload_generation))
        end)
    )luau")
                .has_value());
    CHECK(luau.ReloadGeneration("gui_mod") == 1u);
    CHECK(luau.GuiTree().OwnedNodeCount("gui_mod") == 1u);
    CHECK(luau.GuiTree().Find(btn_id) == nullptr);

    // Stale generation-0 GUI events MUST be rejected cleanly!
    const u64 btn2_id = luau.GuiTree().OwnedNodes("gui_mod")[0]->id;
    auto stale_old_node = luau.DispatchGuiEvent(ModGuiEvent{btn_id, "gui_mod", 0u, ModGuiEventKind::Click, 0.0, ""});
    REQUIRE(stale_old_node.has_value());
    CHECK(*stale_old_node == false);
    auto stale_new_node_old_gen =
        luau.DispatchGuiEvent(ModGuiEvent{btn2_id, "gui_mod", 0u, ModGuiEventKind::Click, 0.0, ""});
    REQUIRE(stale_new_node_old_gen.has_value());
    CHECK(*stale_new_node_old_gen == false);

    // Current generation-1 event dispatches cleanly.
    auto fresh_click = luau.DispatchGuiEvent(ModGuiEvent{btn2_id, "gui_mod", 1u, ModGuiEventKind::Click, 0.0, ""});
    REQUIRE(fresh_click.has_value());
    CHECK(*fresh_click == true);
    REQUIRE(luau.EvalModChunk("gui_mod", "chk2", "assert(saves.get('clicked_v2') ~= nil)").has_value());
}

TEST_CASE("luau_extensibility: retained host-function closure rejects call after removal or reload (zero UAF)") {
    SimRuntime world;
    LuauHost luau{world};

    i32 v1_calls = 0;
    i32 v2_calls = 0;
    luau.RegisterHostFunction(
        "ephemeral", "ping", [&](StrView, Span<const LuauScalar> args) -> Expected<std::vector<LuauScalar>, Str> {
            ++v1_calls;
            const f64 x = (!args.empty() && std::holds_alternative<f64>(args[0])) ? std::get<f64>(args[0]) : 0.0;
            return std::vector<LuauScalar>{x + 1.0};
        });

    REQUIRE(luau.EvalModChunk("retainer", "control.luau", R"luau(
        local retained = ephemeral.ping
        assert(retained(10) == 11)
        events.subscribe("call_retained", function(val)
            local ok, res = pcall(retained, val)
            saves.set("retained_ok", ok and "yes" or "no")
            saves.set("retained_res", tostring(res))
        end)
        events.subscribe("call_live", function(val)
            local ok, res = pcall(function() return ephemeral.ping(val) end)
            saves.set("live_ok", ok and "yes" or "no")
            saves.set("live_res", tostring(res))
        end)
    )luau")
                .has_value());
    CHECK(v1_calls == 1);

    // 1. Remove the host function and invoke the retained Luau closure: must error cleanly (zero UAF).
    luau.RegisterHostFunction("ephemeral", "ping", {});
    world.Events().Enqueue(LuauNamedEvent{"call_retained"_id, 20.0});
    world.Events().Flush();
    CHECK(v1_calls == 1);
    REQUIRE(luau.EvalModChunk("retainer", "chk_removed", "assert(saves.get('retained_ok') == 'no')").has_value());

    // 2. Re-register (reload) the host function with a new implementation: old retained closure MUST STILL fail
    //    (generation mismatch), while the updated table binding succeeds!
    luau.RegisterHostFunction(
        "ephemeral", "ping", [&](StrView, Span<const LuauScalar> args) -> Expected<std::vector<LuauScalar>, Str> {
            ++v2_calls;
            const f64 x = (!args.empty() && std::holds_alternative<f64>(args[0])) ? std::get<f64>(args[0]) : 0.0;
            return std::vector<LuauScalar>{x + 100.0};
        });
    world.Events().Enqueue(LuauNamedEvent{"call_retained"_id, 20.0});
    world.Events().Enqueue(LuauNamedEvent{"call_live"_id, 20.0});
    world.Events().Flush();
    CHECK(v1_calls == 1);
    CHECK(v2_calls == 1);
    REQUIRE(luau.EvalModChunk("retainer", "chk_reloaded", R"luau(
        assert(saves.get("retained_ok") == "no")
        assert(saves.get("live_ok") == "yes")
        assert(saves.get("live_res") == "120")
    )luau")
                .has_value());
}

} // namespace
