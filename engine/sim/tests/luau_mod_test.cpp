#include <engine/sim/luau_host.hpp>

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace engine::sim;
using namespace engine::core::literals;
using Clock = std::chrono::steady_clock;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_two_stage_mod_loader_bridge_and_hot_reload() {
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
    damage_pipe.add_rule("cpp_base"_id, RuleStage::Resolve, 10, [](LuauRuleContext& ctx, bool&) {
        ctx.value *= 2.0;
    });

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
    check(s1.has_value(), s1 ? "" : s1.error().message.c_str());

    // Verify >256 prototypes (300 total) + data-updates + data-final-fixes patches!
    check(luau.prototypes().count("item") == 300u, "expected 300 item prototypes");
    const PrototypeRecord* item1 = luau.prototypes().find("item", "item_1");
    check(item1 != nullptr && item1->numbers.at("power") == 999.0 && item1->flags.at("finalized"),
          "Stage 1 data-updates/data-final-fixes patch mismatch");

    auto s2 = luau.run_stage2_control(ordered);
    check(s2.has_value(), s2 ? "" : s2.error().message.c_str());

    // Tick world: disabled & replaced C++ systems must NOT run!
    world.tick(1.0 / 60.0);
    check(cpp_disabled_runs == 0u, "disabled C++ system still ran");
    check(cpp_replaced_runs == 0u, "replaced C++ system still ran");

    // Execute shared RulePipeline: (100 + 25) * 2 = 250
    LuauRuleContext rctx{100.0, "slash", {}};
    check(damage_pipe.execute(rctx), "damage_formula rule pipeline should not cancel");
    check(std::abs(rctx.value - 250.0) < 1e-6, "Luau RulePipeline override value mismatch");

    // Verify saves.mods["expansion_mod"] persisted in SimWorld::mod_saves()
    check(world.mod_saves().get("expansion_mod").has_value(), "saves.mods[expansion_mod] not persisted");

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
    check(reload_res.has_value(), reload_res ? "" : reload_res.error().message.c_str());

    const f64 reload_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();
    std::cout << "luau_hot_reload_ms=" << reload_ms << "\n";
    check(reload_ms < 5.0, "Luau mod hot reload exceeded 5 ms target");

    // Verify updated rule formula: (100 + 50) * 2 = 300
    LuauRuleContext rctx2{100.0, "slash", {}};
    check(damage_pipe.execute(rctx2), "reloaded damage_formula cancelled unexpectedly");
    check(std::abs(rctx2.value - 300.0) < 1e-6, "reloaded Luau RulePipeline formula mismatch");

    // Verify .d.luau emitter output parses cleanly with Luau's strict Ast parser!
    const Str dts = LuauHost::emit_dts(world, "Core SDK");
    check(dts.find("export type ModAura = {") != Str::npos, "generated .d.luau missing ModAura schema");
    auto parse_res = LuauHost::validate_luau_syntax(dts);
    check(parse_res.has_value(), parse_res ? "" : parse_res.error().message.c_str());
}

void test_sandbox_escapes_and_quotas_blocked() {
    SimWorld world;
    LuauHost luau{world, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};

    // 1. Blocked globals: os, io, loadfile, dofile
    auto r_globals = luau.eval_mod_chunk("untrusted", "globals_check", R"luau(
        assert(os == nil, "os must be nil")
        assert(io == nil, "io must be nil")
        assert(loadfile == nil, "loadfile must be nil")
        assert(dofile == nil, "dofile must be nil")
    )luau");
    check(r_globals.has_value(), r_globals ? "" : r_globals.error().message.c_str());

    // 2. Path traversal via require blocked
    auto r_trav = luau.eval_mod_chunk("untrusted", "traversal", R"luau(
        require("../../etc/passwd")
    )luau");
    check(!r_trav.has_value(), "path traversal require must fail");

    // 3. Infinite loop quota exhaustion cleanly interrupted without crashing host
    auto r_inf = luau.eval_mod_chunk("untrusted", "infinite_loop", R"luau(
        local x = 0
        while true do
            x += 1
        end
    )luau");
    check(!r_inf.has_value(), "infinite loop must be terminated by instruction quota");
    check(r_inf.error().message.find("quota") != Str::npos, "expected quota error message");

    // 4. Host remains healthy and responsive after blocked sandbox attempt
    auto r_after = luau.eval_mod_chunk("trusted", "after_check", R"luau(
        local a = 2 + 2
        assert(a == 4)
    )luau");
    check(r_after.has_value(), "host unhealthy after quota interruption");
}

} // namespace

int main() {
    try {
        test_two_stage_mod_loader_bridge_and_hot_reload();
        test_sandbox_escapes_and_quotas_blocked();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
