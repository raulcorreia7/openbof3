#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/rewind.hpp>
#include <foundation/io/vfs.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace engine::sim;
using namespace engine::core;
using namespace engine::core::literals;

struct TelemetryPod {
    u32 tag = 0;
    i32 delta = 0;
};

inline constexpr u64 kTelemetryPodId = 0x5501ULL;

struct StaticModuleState {
    u32 loads = 0;
    u32 quiesces = 0;
    u32 unloads = 0;
    u32 ticks = 0;
    u32 render_extracts = 0;
    f64 last_alpha = -1.0;
    bool quiesced_before_unload = false;
    bool frame_alloc_ok = false;
    bool scene_alloc_ok = false;
    bool tlsf_ok = false;
    bool telemetry_ok = false;
    bool pod_event_ok = false;
};

StaticModuleState g_static_state{};

bool static_mod_load(const EngineServices* services, bool) {
    if (!engine_validate_services_abi(services)) return false;
    ++g_static_state.loads;

    void* f = services->frame_alloc(services->host, 256u, 32u);
    g_static_state.frame_alloc_ok = (f != nullptr && (reinterpret_cast<uptr>(f) % 32u) == 0u);

    void* s = services->scene_alloc(services->host, 512u, 64u);
    g_static_state.scene_alloc_ok = (s != nullptr && (reinterpret_cast<uptr>(s) % 64u) == 0u);

    void* t = services->tlsf_alloc(services->host, 1024u, 64u);
    if (t != nullptr) {
        std::memset(t, 0x3C, 1024u);
        services->tlsf_free(services->host, t);
        g_static_state.tlsf_ok = true;
    }

    EngineMemoryTelemetry mem_tel{};
    g_static_state.telemetry_ok = services->memory_telemetry(services->host, &mem_tel) && mem_tel.tlsf_capacity > 0u;

    g_static_state.pod_event_ok = service_emit_pod(services, kTelemetryPodId, TelemetryPod{7u, 42});

    service_log(services, LogChannel::Game, LogLevel::Info, "static module loaded", __FILE__, __LINE__);
    return true;
}

void static_mod_quiesce(const EngineServices*, bool) {
    ++g_static_state.quiesces;
    g_static_state.quiesced_before_unload = (g_static_state.unloads == 0u);
}

void static_mod_unload(const EngineServices*, bool) {
    ++g_static_state.unloads;
}

void static_mod_tick(const EngineServices*, f64) {
    ++g_static_state.ticks;
}

void static_mod_render_extract(const EngineServices*, f64 alpha) {
    ++g_static_state.render_extracts;
    g_static_state.last_alpha = alpha;
}

const GameModuleApi kValidStaticModule{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<u32>(sizeof(GameModuleApi)),
    1u,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER |
        ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT,
    "static.contract.test",
    "1.0.0",
    &static_mod_load,
    &static_mod_quiesce,
    &static_mod_unload,
    &static_mod_tick,
    &static_mod_render_extract,
    nullptr,
    nullptr,
};

const GameModuleApi kWrongAbiModule{
    ENGINE_CONTRACT_ABI_VERSION + 99u,
    static_cast<u32>(sizeof(GameModuleApi)),
    1u,
    ENGINE_GAME_MODULE_FLAG_NONE,
    "bad.abi.test",
    "0.0.0",
    &static_mod_load,
    nullptr,
    &static_mod_unload,
    &static_mod_tick,
    nullptr,
    nullptr,
    nullptr,
};

const GameModuleApi kTruncatedSizeModule{
    ENGINE_CONTRACT_ABI_VERSION,
    16u,
    1u,
    ENGINE_GAME_MODULE_FLAG_NONE,
    "bad.size.test",
    "0.0.0",
    &static_mod_load,
    nullptr,
    &static_mod_unload,
    &static_mod_tick,
    nullptr,
    nullptr,
    nullptr,
};

const GameModuleApi* get_valid_static_module() {
    return &kValidStaticModule;
}

const GameModuleApi* get_wrong_abi_module() {
    return &kWrongAbiModule;
}

const GameModuleApi* get_truncated_size_module() {
    return &kTruncatedSizeModule;
}

TEST_CASE("engine_contract: abi_validation_and_engine_services_wiring") {
    SimWorld world;
    GameHost host{world};

    CHECK(engine_validate_services_abi(&host.engine_services()));
    CHECK_FALSE(engine_validate_services_abi(nullptr));

    EngineServices bad_svc = host.engine_services();
    bad_svc.abi_version = ENGINE_CONTRACT_ABI_VERSION + 1u;
    CHECK_FALSE(engine_validate_services_abi(&bad_svc));

    EngineServices tiny_svc = host.engine_services();
    tiny_svc.struct_size = 8u;
    CHECK_FALSE(engine_validate_services_abi(&tiny_svc));

    CHECK(engine_validate_game_module_abi(&kValidStaticModule));
    CHECK_FALSE(engine_validate_game_module_abi(nullptr));
    CHECK_FALSE(engine_validate_game_module_abi(&kWrongAbiModule));
    CHECK_FALSE(engine_validate_game_module_abi(&kTruncatedSizeModule));

    GameModuleApi empty_id_mod = kValidStaticModule;
    empty_id_mod.game_id = "";
    CHECK_FALSE(engine_validate_game_module_abi(&empty_id_mod));

    // Reject bad ABI and truncated struct_size in GameHost::load_static
    CHECK_FALSE(host.load_static(&get_wrong_abi_module));
    CHECK_FALSE(host.is_loaded());
    CHECK_FALSE(host.load_static(&get_truncated_size_module));
    CHECK_FALSE(host.is_loaded());

    // Capture flat POD boundary events from static module + engine lifecycle events on SimWorld's EventBus
    std::vector<TelemetryPod> telemetry_events;
    std::vector<Str> loaded_ids;
    std::vector<Str> unloading_ids;
    auto sub_tel = world.event_bus().subscribe<PodBoundaryEvent>([&](const PodBoundaryEvent& ev) {
        if (ev.type_id == kTelemetryPodId && ev.payload.size() == sizeof(TelemetryPod)) {
            TelemetryPod pod{};
            std::memcpy(&pod, ev.payload.data(), sizeof(pod));
            telemetry_events.push_back(pod);
        }
    });
    auto sub_load = world.event_bus().subscribe<GameModuleLoadedEvent>(
        [&](const GameModuleLoadedEvent& ev) { loaded_ids.push_back(ev.game_id); });
    auto sub_unload = world.event_bus().subscribe<GameModuleUnloadingEvent>(
        [&](const GameModuleUnloadingEvent& ev) { unloading_ids.push_back(ev.game_id); });

    g_static_state = {};
    REQUIRE(host.load_static(&get_valid_static_module));
    CHECK(host.is_loaded());
    CHECK(host.is_module_contract());
    CHECK(host.active_game_id() == "static.contract.test");
    CHECK(g_static_state.loads == 1u);
    CHECK(g_static_state.frame_alloc_ok);
    CHECK(g_static_state.scene_alloc_ok);
    CHECK(g_static_state.tlsf_ok);
    CHECK(g_static_state.telemetry_ok);
    CHECK(g_static_state.pod_event_ok);
    REQUIRE(loaded_ids.size() == 1u);
    CHECK(loaded_ids[0] == "static.contract.test");

    // Deferred TelemetryEvent emitted in on_load flushes during tick()
    CHECK(telemetry_events.empty());
    host.tick(1.0 / 60.0);
    CHECK(g_static_state.ticks == 1u);
    host.render_extract(0.375);
    CHECK(g_static_state.render_extracts == 1u);
    CHECK(g_static_state.last_alpha == doctest::Approx(0.375));
    host.render_extract(2.5);
    CHECK(g_static_state.last_alpha == doctest::Approx(1.0));
    REQUIRE(telemetry_events.size() == 1u);
    CHECK(telemetry_events[0].tag == 7u);
    CHECK(telemetry_events[0].delta == 42);

    // Scene reset through EngineServices updates SimWorld scene arena + fires SceneResetEvent
    u64 reset_gen = 0;
    Str reset_name;
    auto sub_reset = world.event_bus().subscribe<SceneResetEvent>([&](const SceneResetEvent& ev) {
        reset_gen = ev.generation;
        reset_name = ev.scene_name;
    });
    host.engine_services().scene_reset(host.engine_services().host, "castle_courtyard", true);
    CHECK(reset_gen == 1u);
    CHECK(reset_name == "castle_courtyard");
    CHECK(world.memory().telemetry().scene_used == 0u);
    CHECK(world.memory().telemetry().scene_committed == 0u);

    host.unload();
    CHECK(g_static_state.quiesces == 1u);
    CHECK(g_static_state.quiesced_before_unload);
    CHECK(g_static_state.unloads == 1u);
    REQUIRE(unloading_ids.size() == 1u);
    CHECK(unloading_ids[0] == "static.contract.test");
}

TEST_CASE("engine_contract: typed_event_bus_immediate_deferred_and_scoped_lifetime") {
    SimWorld world;

    struct MemberListener {
        i32 sum = 0;
        void on_ev(const TelemetryPod& ev) { sum += ev.delta; }
    } listener;

    ConnectionGroup group;
    world.event_bus().connect_scoped<TelemetryPod, &MemberListener::on_ev>(group, listener);

    i32 lambda_sum = 0;
    {
        auto sub =
            world.event_bus().subscribe<TelemetryPod>([&](const TelemetryPod& ev) { lambda_sum += ev.delta * 2; });

        // Immediate trigger delivers synchronously
        world.event_bus().trigger<TelemetryPod>(TelemetryPod{1u, 5});
        CHECK(listener.sum == 5);
        CHECK(lambda_sum == 10);

        // Deferred emit waits until flush()
        world.event_bus().emit<TelemetryPod>(TelemetryPod{2u, 10});
        CHECK(listener.sum == 5);
        CHECK(lambda_sum == 10);

        world.event_bus().flush();
        CHECK(listener.sum == 15);
        CHECK(lambda_sum == 30);
    }

    // Lambda subscription auto-disconnected; member listener still active
    world.event_bus().trigger<TelemetryPod>(TelemetryPod{3u, 4});
    CHECK(listener.sum == 19);
    CHECK(lambda_sum == 30);

    // ConnectionGroup disconnect stops member listener
    group.disconnect_all();
    world.event_bus().trigger<TelemetryPod>(TelemetryPod{4u, 99});
    CHECK(listener.sum == 19);

    // Frame lifecycle events fire through begin_frame() / end_frame()
    u64 seen_begin = 0;
    u64 seen_end = 0;
    auto sub_b =
        world.event_bus().subscribe<FrameBeginEvent>([&](const FrameBeginEvent& ev) { seen_begin = ev.frame_index; });
    auto sub_e =
        world.event_bus().subscribe<FrameEndEvent>([&](const FrameEndEvent& ev) { seen_end = ev.frame_index; });
    world.begin_frame(1.0 / 60.0);
    world.end_frame();
    CHECK(seen_begin == 1u);
    CHECK(seen_end == 1u);

    // Destroying EventBus before EventSubscription must be UAF-free
    EventSubscription dangling_guard;
    {
        EventBus local_bus;
        dangling_guard = local_bus.subscribe<TelemetryPod>([](const TelemetryPod&) {});
        CHECK(dangling_guard.active());
    }
    CHECK_FALSE(dangling_guard.active());
    dangling_guard.reset();
}

TEST_CASE("engine_contract: luau_script_hot_reload_preserves_world_and_rolls_back_on_errors") {
    SimWorld world;
    LuauHost luau{world, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};

    auto& dmg_pipe = world.rules().get_or_create<LuauRuleContext>("combat_dmg"_id);
    dmg_pipe.add_rule("base"_id, RuleStage::Resolve, 10, [](LuauRuleContext& ctx, bool&) { ctx.value *= 2.0; });

    std::vector<ScriptReloadedEvent> reload_events;
    auto sub_reload = world.event_bus().subscribe<ScriptReloadedEvent>(
        [&](const ScriptReloadedEvent& ev) { reload_events.push_back(ev); });

    // Seed an EnTT entity directly in C++ so we verify world state survives every reload/rollback
    const entt::entity hero = world.registry().create();
    world.registry().emplace<Transform>(hero, Transform{Vec3{10.0f, 20.0f, 30.0f}});

    ModScriptSet mod{};
    mod.mod_id = "battle_mod";
    mod.control_luau = R"luau(
        local state_bonus = 15
        saves.set("phase", "v1_active")
        saves.set("ticks", "0")
        systems.register("Sim", "battle_mod_tick", function(dt)
            local cur = tonumber(saves.get("ticks")) or 0
            saves.set("ticks", tostring(cur + 1))
        end, 5)
        rules.add("combat_dmg", "mod_add", "before", 1, function(v, cancelled)
            return v + state_bonus, cancelled
        end)
        events.subscribe("battle_ping", function(p)
            saves.set("last_ping", "v1:" .. tostring(p))
        end)
        ui.action { id = "status", label = "Status", on_press = function() return "v1_ok" end }
    )luau";

    const std::array<ModScriptSet, 1> mods{mod};
    auto init_res = luau.run_stage2_control(mods);
    REQUIRE_MESSAGE(init_res.has_value(), (init_res ? "" : init_res.error().message.c_str()));

    world.events().enqueue(LuauNamedEvent{"battle_ping"_id, 7.0});
    world.tick(1.0 / 60.0);
    CHECK(luau.activate_option("battle_mod", "status").value_or("") == "v1_ok");

    LuauRuleContext c1{100.0, "hit", {}};
    REQUIRE(dmg_pipe.execute(c1));
    CHECK(c1.value == doctest::Approx(230.0)); // (100 + 15) * 2

    // 1. Syntax error rollback: must fail without touching v1 rule, system, saves, or EnTT state.
    auto bad_syntax = luau.reload_mod("battle_mod", "function broken( return end");
    CHECK_FALSE(bad_syntax.has_value());
    CHECK(luau.reload_generation("battle_mod") == 0u);
    REQUIRE(reload_events.size() == 1u);
    CHECK_FALSE(reload_events.back().succeeded);

    LuauRuleContext c_after_syntax{100.0, "hit", {}};
    REQUIRE(dmg_pipe.execute(c_after_syntax));
    CHECK(c_after_syntax.value == doctest::Approx(230.0));
    CHECK(luau.activate_option("battle_mod", "status").value_or("") == "v1_ok");

    // 2. Runtime error rollback: failing script mutates saves AND registers bogus hooks BEFORE throwing!
    const Str runtime_boom = R"luau(
        saves.set("phase", "CORRUPTED")
        rules.add("combat_dmg", "mod_add", "before", 1, function(v, cancelled)
            return v + 9999, cancelled
        end)
        ui.action { id = "status", label = "Status", on_press = function() return "broken" end }
        error("simulated runtime crash during hot reload")
    )luau";
    auto bad_runtime = luau.reload_mod("battle_mod", runtime_boom);
    CHECK_FALSE(bad_runtime.has_value());
    CHECK(bad_runtime.error().message.contains("simulated runtime crash"));
    CHECK(luau.reload_generation("battle_mod") == 0u);
    REQUIRE(reload_events.size() == 2u);
    CHECK_FALSE(reload_events.back().succeeded);

    // Verify v1 rule, v1 system, v1 event handler, v1 UI option, v1 saves, and EnTT entity are 100% intact!
    LuauRuleContext c_after_rt{100.0, "hit", {}};
    REQUIRE(dmg_pipe.execute(c_after_rt));
    CHECK(c_after_rt.value == doctest::Approx(230.0));
    CHECK(luau.activate_option("battle_mod", "status").value_or("") == "v1_ok");

    world.events().enqueue(LuauNamedEvent{"battle_ping"_id, 9.0});
    world.tick(1.0 / 60.0);
    REQUIRE(world.registry().valid(hero));
    CHECK(world.registry().get<Transform>(hero).position.x == doctest::Approx(10.0f));

    // 3. Instruction quota exceeded during reload must also roll back cleanly to v1!
    const Str infinite_loop = R"luau(
        saves.set("phase", "INFINITE")
        while true do end
    )luau";
    auto bad_quota = luau.reload_mod("battle_mod", infinite_loop);
    CHECK_FALSE(bad_quota.has_value());
    CHECK(bad_quota.error().message.contains("quota"));
    CHECK(luau.reload_generation("battle_mod") == 0u);

    // 4. Valid live hot-reload from mounted VFS memory: verifies the higher-priority source wins,
    //    v1 saves were rolled back (not CORRUPTED/INFINITE), and ticks advanced cleanly (2 ticks total),
    //    then upgrades formula to +40!
    const auto to_bytes = [](StrView text) {
        std::vector<byte> out(text.size());
        if (!text.empty()) std::memcpy(out.data(), text.data(), text.size());
        return out;
    };
    constexpr StrView script_path = "mods/battle_mod/scripts/control.luau";
    const Str v2_source = R"luau(
        assert(saves.get("phase") == "v1_active", "saves were corrupted by failed reload!")
        assert(saves.get("ticks") == "2", "v1 system did not keep ticking after rollback!")
        assert(saves.get("last_ping") == "v1:9", "v1 event handler did not survive rollback!")
        saves.set("phase", "v2_active")
        rules.add("combat_dmg", "mod_add", "before", 1, function(v, cancelled)
            return v + 40, cancelled
        end)
        ui.action { id = "status", label = "Status", on_press = function() return "v2_ok" end }
    )luau";
    auto shadow_mount = foundation::io::make_memory_mount({
        {Str(script_path), to_bytes("error('lower priority source must not win')")},
    });
    REQUIRE(shadow_mount.has_value());
    foundation::io::vfs files;
    files.add(*shadow_mount, 10);
    auto memory_mount = foundation::io::make_memory_mount({
        {Str(script_path), to_bytes(v2_source)},
    });
    REQUIRE(memory_mount.has_value());
    files.add(*memory_mount, 20);

    auto missing = luau.reload_mod_from_file("battle_mod", files, "mods/battle_mod/scripts/missing.luau");
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().message.contains("not found"));
    auto directory = luau.reload_mod_from_file("battle_mod", files, "mods/battle_mod/scripts");
    REQUIRE_FALSE(directory.has_value());
    CHECK(directory.error().message.contains("not found"));
    CHECK(luau.reload_generation("battle_mod") == 0u);

    auto ok_reload = luau.reload_mod_from_file("battle_mod", files, script_path);
    REQUIRE_MESSAGE(ok_reload.has_value(), (ok_reload ? "" : ok_reload.error().message.c_str()));
    CHECK(luau.reload_generation("battle_mod") == 1u);
    CHECK(reload_events.back().succeeded);
    CHECK(luau.activate_option("battle_mod", "status").value_or("") == "v2_ok");

    LuauRuleContext c_v2{100.0, "hit", {}};
    REQUIRE(dmg_pipe.execute(c_v2));
    CHECK(c_v2.value == doctest::Approx(280.0)); // (100 + 40) * 2
    CHECK(world.registry().valid(hero));
    CHECK(world.registry().get<Transform>(hero).position.z == doctest::Approx(30.0f));

    // 5. Bounded VFS read rejects scripts above LuauQuotas::max_script_bytes without reloading.
    SimWorld limited_world;
    LuauHost limited{limited_world, LuauQuotas{usize{16} * 1024 * 1024, 50'000, 32}};
    auto oversized_mount = foundation::io::make_memory_mount({
        {"mods/oversized/control.luau", to_bytes(Str(33, 'x'))},
    });
    REQUIRE(oversized_mount.has_value());
    files.add(*oversized_mount);
    auto too_large = limited.reload_mod_from_file("oversized", files, "mods/oversized/control.luau");
    REQUIRE_FALSE(too_large.has_value());
    CHECK(too_large.error().message.contains("too large"));
}

TEST_CASE("engine_contract: luau_max_script_bytes_covers_eval_reload_data_and_control") {
    constexpr usize kLimit = 96;
    const LuauQuotas quotas{usize{16} * 1024 * 1024, 50'000, kLimit};
    const auto pad_to_limit = [](StrView base) {
        Str out(base);
        if (out.size() < kLimit) out.append(kLimit - out.size(), ' ');
        return out;
    };

    SimWorld world;
    LuauHost luau{world, quotas};

    // Evaluation accepts the exact limit and rejects one byte over before compile or execution.
    CHECK(luau.eval_mod_chunk("eval_mod", "eval_ok", pad_to_limit("local a = 1")).has_value());
    auto eval_too_large = luau.eval_mod_chunk("eval_mod", "eval_big", pad_to_limit("local a = 1") + " ");
    REQUIRE_FALSE(eval_too_large.has_value());
    CHECK(eval_too_large.error().message.contains("too large"));

    // Stage 1 data phases accept exact-limit scripts and reject each phase one byte over.
    ModScriptSet data_mod{};
    data_mod.mod_id = "data_mod";
    data_mod.data_luau = pad_to_limit(R"luau(data.extend({{type = "item", id = "quota_item"}}))luau");
    data_mod.data_updates_luau = pad_to_limit(R"luau(data.patch("item", "quota_item", {power = 2}))luau");
    data_mod.data_final_fixes_luau = pad_to_limit(R"luau(data.patch("item", "quota_item", {finalized = true}))luau");
    const std::array<ModScriptSet, 1> data_mods{data_mod};
    auto data_ok = luau.run_stage1_data(data_mods);
    REQUIRE_MESSAGE(data_ok.has_value(), (data_ok ? "" : data_ok.error().message.c_str()));
    const PrototypeRecord* quota_item = luau.prototypes().find("item", "quota_item");
    REQUIRE(quota_item != nullptr);
    CHECK(quota_item->numbers.at("power") == doctest::Approx(2.0));
    CHECK(quota_item->flags.at("finalized"));

    const Str too_big_data = pad_to_limit(R"luau(data.extend({{type = "item", id = "over"}}))luau") + " ";
    for (i32 phase = 0; phase < 3; ++phase) {
        ModScriptSet over{};
        over.mod_id = "data_over";
        if (phase == 0)
            over.data_luau = too_big_data;
        else if (phase == 1)
            over.data_updates_luau = too_big_data;
        else
            over.data_final_fixes_luau = too_big_data;
        const std::array<ModScriptSet, 1> over_mods{over};
        auto rejected = luau.run_stage1_data(over_mods);
        REQUIRE_FALSE(rejected.has_value());
        CHECK(rejected.error().message.contains("too large"));
    }

    // Stage 2 control accepts the exact limit and rejects one byte over.
    auto& pipe = world.rules().get_or_create<LuauRuleContext>("quota_pipe"_id);
    ModScriptSet live{};
    live.mod_id = "live_mod";
    live.control_luau =
        pad_to_limit(R"luau(rules.add("quota_pipe", "r", "before", 1, function(v) return v + 7 end))luau");
    const std::array<ModScriptSet, 1> live_mods{live};
    auto control_ok = luau.run_stage2_control(live_mods);
    REQUIRE_MESSAGE(control_ok.has_value(), (control_ok ? "" : control_ok.error().message.c_str()));
    LuauRuleContext c1{100.0, "hit", {}};
    REQUIRE(pipe.execute(c1));
    CHECK(c1.value == doctest::Approx(107.0));

    ModScriptSet over_control{};
    over_control.mod_id = "over_control";
    over_control.control_luau = pad_to_limit(R"luau(saves.set("control", "over"))luau") + " ";
    const std::array<ModScriptSet, 1> over_control_mods{over_control};
    auto control_rejected = luau.run_stage2_control(over_control_mods);
    REQUIRE_FALSE(control_rejected.has_value());
    CHECK(control_rejected.error().message.contains("too large"));

    // Direct reload accepts the exact limit and updates the live rule.
    const Str reload_ok =
        pad_to_limit(R"luau(rules.add("quota_pipe", "r", "before", 1, function(v) return v + 9 end))luau");
    auto reload_accepted = luau.reload_mod("live_mod", reload_ok);
    REQUIRE_MESSAGE(reload_accepted.has_value(), (reload_accepted ? "" : reload_accepted.error().message.c_str()));
    CHECK(luau.reload_generation("live_mod") == 1u);
    LuauRuleContext c2{100.0, "hit", {}};
    REQUIRE(pipe.execute(c2));
    CHECK(c2.value == doctest::Approx(109.0));

    // An oversized, syntactically invalid reload fails on size before parsing and preserves the live rule.
    const Str reload_too_big =
        pad_to_limit(R"luau(rules.add("quota_pipe", "r", "before", 1, function(v) return v + 9999 end) error()luau") +
        " ";
    auto reload_rejected = luau.reload_mod("live_mod", reload_too_big);
    REQUIRE_FALSE(reload_rejected.has_value());
    CHECK(reload_rejected.error().message.contains("too large"));
    CHECK(luau.reload_generation("live_mod") == 1u);
    LuauRuleContext c3{100.0, "hit", {}};
    REQUIRE(pipe.execute(c3));
    CHECK(c3.value == doctest::Approx(109.0));
}

TEST_CASE("engine_contract: rewind_buffer_exact_memory_accounting") {
    constexpr usize kMaxBytes = 4096u;
    constexpr usize kFrameRawBytes = 16u * 1024u;
    RewindBuffer rewind{kMaxBytes};

    std::vector<byte> raw(kFrameRawBytes, byte{0});
    for (u64 tick = 1; tick <= 100; ++tick) {
        // Highly compressible payload: LZ4 compresses 16 KiB down to ~100 bytes,
        // exposing any capacity leak from LZ4_compressBound() (~16.4 KiB per frame).
        std::ranges::fill(raw, static_cast<byte>(tick & 0xFFu));
        raw[0] = static_cast<byte>((tick >> 8u) & 0xFFu);
        raw[kFrameRawBytes - 1u] = static_cast<byte>(tick & 0x7Fu);

        REQUIRE(rewind.push_frame(tick, ByteSpan{raw}));
        CHECK(rewind.compressed_bytes() <= kMaxBytes);
        CHECK(rewind.allocated_bytes() == rewind.compressed_bytes());
        CHECK(rewind.allocated_bytes() <= kMaxBytes);
    }

    CHECK(rewind.frame_count() > 1u);
    std::vector<byte> restored;
    u64 restored_tick = 0;
    REQUIRE(rewind.step_back(restored, &restored_tick));
    CHECK(restored_tick == 100u);
    CHECK(restored == raw);

    rewind.clear();
    CHECK(rewind.frame_count() == 0u);
    CHECK(rewind.compressed_bytes() == 0u);
    CHECK(rewind.allocated_bytes() == 0u);
}

struct PlayStorageState {
    u32 magic;
    u32 ticks;
};

constexpr u32 kPlayStorageMagic = 0x504C5931u;

PlayStorageState* play_storage(const EngineServices* services) {
    return static_cast<PlayStorageState*>(
        services->instance_storage(services->host, sizeof(PlayStorageState), alignof(PlayStorageState)));
}

bool play_load(const EngineServices* services, bool) {
    if (!engine_supports_play(services)) return false;
    PlayStorageState* state = play_storage(services);
    if (state == nullptr || state->magic != 0u || state->ticks != 0u) return false;
    state->magic = kPlayStorageMagic;
    if (play_storage(services) != state) return false;

    // Activation callbacks run before the module is fully loaded and cannot present yet.
    const EngineDrawList activation_draw{{0.0f, 0.0f, 0.0f, 1.0f}, nullptr, 0u};
    return !services->draw_2d(services->host, &activation_draw);
}

void play_tick(const EngineServices* services, f64) {
    if (PlayStorageState* state = play_storage(services)) ++state->ticks;
}

void play_unload(const EngineServices* services, bool) {
    PlayStorageState* state = play_storage(services);
    const EngineDrawList empty_draw{{0.0f, 0.0f, 0.0f, 1.0f}, nullptr, 0u};
    CHECK_FALSE(services->draw_2d(services->host, &empty_draw));
    REQUIRE(state != nullptr);
    CHECK(state->magic == kPlayStorageMagic);
}

const GameModuleApi* get_play_module() {
    static const GameModuleApi api{
        ENGINE_CONTRACT_ABI_VERSION,
        static_cast<u32>(sizeof(GameModuleApi)),
        1u,
        ENGINE_GAME_MODULE_FLAG_NONE,
        "play.storage.fixture",
        "1.0.0",
        &play_load,
        nullptr,
        &play_unload,
        &play_tick,
        nullptr,
        nullptr,
        nullptr,
    };
    return &api;
}

TEST_CASE("engine_contract: play_services_prefix_compatibility_and_tail_probes") {
    SimWorld world;
    GameHost host{world};
    const EngineServices& host_svc = host.engine_services();
    CHECK(engine_supports_play(&host_svc));
    CHECK_FALSE(engine_supports_play(nullptr));

    EngineServices legacy = host_svc;
    legacy.struct_size = static_cast<u32>(offsetof(EngineServices, instance_storage));
    CHECK(engine_validate_services_abi(&legacy));
    CHECK_FALSE(engine_supports_play(&legacy));
    legacy.struct_size -= 1u;
    CHECK_FALSE(engine_validate_services_abi(&legacy));

    EngineServices short_tail = host_svc;
    short_tail.struct_size = static_cast<u32>(offsetof(EngineServices, draw_2d));
    CHECK(engine_validate_services_abi(&short_tail));
    CHECK_FALSE(engine_supports_play(&short_tail));
    CHECK(engine_supports_system_registration(&host_svc));
    CHECK(engine_supports_frame_hud(&host_svc));
    CHECK_FALSE(engine_supports_system_registration(&short_tail));
    CHECK_FALSE(engine_supports_frame_hud(&short_tail));
    CHECK_FALSE(engine_supports_system_registration(nullptr));
    CHECK_FALSE(engine_supports_frame_hud(nullptr));

    EngineServices no_sys = host_svc;
    no_sys.struct_size = static_cast<u32>(offsetof(EngineServices, register_system));
    CHECK(engine_supports_play(&no_sys));
    CHECK_FALSE(engine_supports_system_registration(&no_sys));
    CHECK_FALSE(engine_supports_frame_hud(&no_sys));

    EngineServices no_hud = host_svc;
    no_hud.struct_size = static_cast<u32>(offsetof(EngineServices, submit_hud));
    CHECK(engine_supports_system_registration(&no_hud));
    CHECK_FALSE(engine_supports_frame_hud(&no_hud));

    const u32 caps[] = {ENGINE_SERVICE_CAP_INSTANCE_STORAGE, ENGINE_SERVICE_CAP_INPUT, ENGINE_SERVICE_CAP_DRAW_2D};
    for (const u32 cap : caps) {
        EngineServices missing = host_svc;
        missing.capability_flags &= ~cap;
        CHECK_FALSE(engine_supports_play(&missing));
    }

    EngineServices probe = host_svc;
    probe.instance_storage = nullptr;
    CHECK_FALSE(engine_supports_play(&probe));
    probe = host_svc;
    probe.read_input = nullptr;
    CHECK_FALSE(engine_supports_play(&probe));
    probe = host_svc;
    probe.draw_2d = nullptr;
    CHECK_FALSE(engine_supports_play(&probe));
    probe = host_svc;
    probe.abi_version = ENGINE_CONTRACT_ABI_VERSION + 1u;
    CHECK_FALSE(engine_supports_play(&probe));
}

TEST_CASE("engine_contract: static_module_play_storage_isolation_and_lifetime") {
    SimWorld world_a;
    SimWorld world_b;
    GameHost host_a{world_a};
    GameHost host_b{world_b};
    const auto request = [](const EngineServices& svc, usize size, usize alignment) {
        return svc.instance_storage(svc.host, size, alignment);
    };
    CHECK(request(host_a.engine_services(), sizeof(PlayStorageState), alignof(PlayStorageState)) == nullptr);
    REQUIRE(host_a.load_static(&get_play_module));
    REQUIRE(host_b.load_static(&get_play_module));
    const EngineServices& svc_a = host_a.engine_services();
    const EngineServices& svc_b = host_b.engine_services();

    auto* state_a = static_cast<PlayStorageState*>(request(svc_a, sizeof(PlayStorageState), alignof(PlayStorageState)));
    auto* state_b = static_cast<PlayStorageState*>(request(svc_b, sizeof(PlayStorageState), alignof(PlayStorageState)));
    REQUIRE(state_a != nullptr);
    REQUIRE(state_b != nullptr);
    CHECK(state_a != state_b);
    CHECK(state_a->magic == kPlayStorageMagic);
    CHECK(state_b->magic == kPlayStorageMagic);
    CHECK(state_a->ticks == 0u);
    CHECK(state_b->ticks == 0u);
    CHECK(request(svc_a, 0u, alignof(PlayStorageState)) == nullptr);
    CHECK(request(svc_a, sizeof(PlayStorageState), 3u) == nullptr);
    CHECK(request(svc_a, sizeof(PlayStorageState) + 8u, alignof(PlayStorageState)) == nullptr);
    CHECK(request(svc_a, sizeof(PlayStorageState), alignof(PlayStorageState)) == state_a);

    host_a.tick(1.0 / 60.0);
    host_a.tick(1.0 / 60.0);
    host_b.tick(1.0 / 60.0);
    CHECK(state_a->ticks == 2u);
    CHECK(state_b->ticks == 1u);

    host_a.unload();
    CHECK_FALSE(host_a.is_loaded());
    CHECK(request(svc_a, sizeof(PlayStorageState), alignof(PlayStorageState)) == nullptr);
    CHECK(host_b.is_loaded());
    host_b.tick(1.0 / 60.0);
    CHECK(state_b->ticks == 2u);

    REQUIRE(host_a.load_static(&get_play_module));
    REQUIRE(play_storage(&svc_a) != nullptr);
    CHECK(play_storage(&svc_a)->ticks == 0u);
    CHECK(state_b->ticks == 2u);
    host_a.unload();
    host_b.unload();
}

TEST_CASE("engine_contract: play_input_and_copied_draws_reject_invalid_data") {
    SimWorld world;
    GameHost host{world};
    auto& bridge = world.registry().ctx().emplace<HostBridge>();
    bridge.width = 1280u;
    bridge.height = 720u;
    bridge.input.held_mask = ENGINE_INPUT_UP | ENGINE_INPUT_CONFIRM | ENGINE_INPUT_MENU;
    bridge.input.pressed_mask = ENGINE_INPUT_CONFIRM;
    bridge.input.move_x = 0.5f;
    bridge.input.move_y = -0.25f;

    EngineQuad quads[2] = {
        {0.1f, 0.2f, 0.3f, 0.4f, {1.0f, 0.5f, 0.25f, 1.0f}, 3u},
        {0.5f, 0.6f, 0.0f, 0.1f, {0.0f, 0.0f, 0.0f, 0.0f}, 7u},
    };
    const EngineQuad original[2] = {quads[0], quads[1]};
    EngineDrawList list{{0.125f, 0.25f, 0.5f, 1.0f}, quads, 2u};
    const EngineServices& svc = host.engine_services();
    CHECK(svc.instance_storage(svc.host, sizeof(PlayStorageState), alignof(PlayStorageState)) == nullptr);
    CHECK_FALSE(svc.draw_2d(svc.host, &list));
    REQUIRE(host.load_static(&get_play_module));
    CHECK(engine_supports_play(&svc));

    EngineGameInput input{};
    REQUIRE(svc.read_input(svc.host, &input));
    CHECK(input.held_mask == bridge.input.held_mask);
    CHECK(input.pressed_mask == bridge.input.pressed_mask);
    CHECK(input.move_x == doctest::Approx(0.5f));
    CHECK(input.move_y == doctest::Approx(-0.25f));
    CHECK(input.width == 1280u);
    CHECK(input.height == 720u);
    CHECK_FALSE(svc.read_input(svc.host, nullptr));

    REQUIRE(svc.draw_2d(svc.host, &list));
    auto& output = bridge.frame;
    CHECK(output.clear_color.x == doctest::Approx(0.125f));
    CHECK(output.clear_color.y == doctest::Approx(0.25f));
    CHECK(output.clear_color.z == doctest::Approx(0.5f));
    CHECK(output.clear_color.w == doctest::Approx(1.0f));
    REQUIRE(output.quads.size() == 2u);
    CHECK(output.quads[0].x == doctest::Approx(0.1f));
    CHECK(output.quads[0].w == doctest::Approx(0.3f));
    CHECK(output.quads[0].rgba.x == doctest::Approx(1.0f));
    CHECK(output.quads[0].rgba.y == doctest::Approx(0.5f));
    CHECK(output.quads[0].layer == 3u);
    CHECK(output.quads[1].layer == 7u);
    quads[0].x = 0.9f;
    CHECK(output.quads[0].x == doctest::Approx(0.1f));

    const auto saved = output.quads;
    const Vec4 saved_clear = output.clear_color;
    const auto check_unchanged = [&] {
        REQUIRE(output.quads.size() == saved.size());
        for (usize i = 0; i < saved.size(); ++i) {
            const auto& a = output.quads[i];
            const auto& b = saved[i];
            CHECK(a.x == b.x);
            CHECK(a.y == b.y);
            CHECK(a.w == b.w);
            CHECK(a.h == b.h);
            CHECK(a.rgba.x == b.rgba.x);
            CHECK(a.rgba.w == b.rgba.w);
            CHECK(a.layer == b.layer);
        }
        CHECK(output.clear_color.x == saved_clear.x);
        CHECK(output.clear_color.w == saved_clear.w);
    };
    const float nan = std::nanf("");
    EngineDrawList bad_clear = list;
    bad_clear.clear_color.r = nan;
    CHECK_FALSE(svc.draw_2d(svc.host, &bad_clear));
    check_unchanged();

    EngineQuad bad = original[0];
    bad.x = nan;
    EngineDrawList bad_list{list.clear_color, &bad, 1u};
    CHECK_FALSE(svc.draw_2d(svc.host, &bad_list));
    check_unchanged();
    bad = original[0];
    bad.w = -1.0f;
    CHECK_FALSE(svc.draw_2d(svc.host, &bad_list));
    check_unchanged();
    bad = original[0];
    bad.color.a = 1.5f;
    CHECK_FALSE(svc.draw_2d(svc.host, &bad_list));
    check_unchanged();

    EngineDrawList null_quads{list.clear_color, nullptr, 1u};
    CHECK_FALSE(svc.draw_2d(svc.host, &null_quads));
    check_unchanged();
    EngineDrawList oversized{list.clear_color, original, ~usize{0}};
    CHECK_FALSE(svc.draw_2d(svc.host, &oversized));
    check_unchanged();
    CHECK_FALSE(svc.draw_2d(svc.host, nullptr));

    bridge.width = 0u;
    bridge.height = 0u;
    EngineGameInput headless{};
    REQUIRE(svc.read_input(svc.host, &headless));
    CHECK(headless.width == 0u);
    CHECK(headless.height == 0u);
    CHECK_FALSE(svc.draw_2d(svc.host, &list));
    check_unchanged();

    bridge.width = 1280u;
    bridge.height = 720u;
    bridge.quad_capacity = 1u;
    CHECK_FALSE(svc.draw_2d(svc.host, &list));
    check_unchanged();
    bridge.quad_capacity = 2u;
    host.unload();
    CHECK(svc.instance_storage(svc.host, sizeof(PlayStorageState), alignof(PlayStorageState)) == nullptr);
    CHECK_FALSE(svc.draw_2d(svc.host, &list));
    check_unchanged();

    SimWorld bare_world;
    GameHost bare_host{bare_world};
    REQUIRE(bare_host.load_static(&get_play_module));
    EngineGameInput none{};
    CHECK_FALSE(bare_host.engine_services().read_input(bare_host.engine_services().host, &none));
    CHECK_FALSE(bare_host.engine_services().draw_2d(bare_host.engine_services().host, &list));
}

} // namespace
