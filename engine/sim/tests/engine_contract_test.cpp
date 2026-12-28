#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace sim;
using namespace core;
using namespace core::literals;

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

bool StaticModLoad(const EngineServices* services, bool) {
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
    g_static_state.telemetry_ok = services->memory_telemetry(services->host, &mem_tel) && mem_tel.frame_used > 0u;

    g_static_state.pod_event_ok = ServiceEmitPod(services, kTelemetryPodId, TelemetryPod{7u, 42});

    ServiceLog(services, LogChannel::Game, LogLevel::Info, "static module loaded", __FILE__, __LINE__);
    return true;
}

void StaticModQuiesce(const EngineServices*, bool) {
    ++g_static_state.quiesces;
    g_static_state.quiesced_before_unload = (g_static_state.unloads == 0u);
}

void StaticModUnload(const EngineServices*, bool) {
    ++g_static_state.unloads;
}

void StaticModTick(const EngineServices*, f64) {
    ++g_static_state.ticks;
}

void StaticModRenderExtract(const EngineServices*, f64 alpha) {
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
    &StaticModLoad,
    &StaticModQuiesce,
    &StaticModUnload,
    &StaticModTick,
    &StaticModRenderExtract,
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
    &StaticModLoad,
    nullptr,
    &StaticModUnload,
    &StaticModTick,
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
    &StaticModLoad,
    nullptr,
    &StaticModUnload,
    &StaticModTick,
    nullptr,
    nullptr,
    nullptr,
};

const GameModuleApi* GetValidStaticModule() {
    return &kValidStaticModule;
}

const GameModuleApi* GetWrongAbiModule() {
    return &kWrongAbiModule;
}

const GameModuleApi* GetTruncatedSizeModule() {
    return &kTruncatedSizeModule;
}

TEST_CASE("engine_contract: abi_validation_and_engine_services_wiring") {
    SimRuntime world;
    GameHost host{world};

    CHECK(engine_validate_services_abi(&host.Services()));
    CHECK_FALSE(engine_validate_services_abi(nullptr));

    EngineServices bad_svc = host.Services();
    bad_svc.abi_version = ENGINE_CONTRACT_ABI_VERSION + 1u;
    CHECK_FALSE(engine_validate_services_abi(&bad_svc));

    EngineServices tiny_svc = host.Services();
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
    CHECK_FALSE(host.LoadStatic(&GetWrongAbiModule));
    CHECK_FALSE(host.IsLoaded());
    CHECK_FALSE(host.LoadStatic(&GetTruncatedSizeModule));
    CHECK_FALSE(host.IsLoaded());

    // Capture flat POD boundary events from static module + engine lifecycle events on SimRuntime's EventBus
    std::vector<TelemetryPod> telemetry_events;
    std::vector<Str> loaded_ids;
    std::vector<Str> unloading_ids;
    auto sub_tel = world.EventsBus().Subscribe<PodBoundaryEvent>([&](const PodBoundaryEvent& ev) {
        if (ev.type_id == kTelemetryPodId && ev.payload.size() == sizeof(TelemetryPod)) {
            TelemetryPod pod{};
            std::memcpy(&pod, ev.payload.data(), sizeof(pod));
            telemetry_events.push_back(pod);
        }
    });
    auto sub_load = world.EventsBus().Subscribe<GameModuleLoadedEvent>(
        [&](const GameModuleLoadedEvent& ev) { loaded_ids.push_back(ev.game_id); });
    auto sub_unload = world.EventsBus().Subscribe<GameModuleUnloadingEvent>(
        [&](const GameModuleUnloadingEvent& ev) { unloading_ids.push_back(ev.game_id); });

    g_static_state = {};
    REQUIRE(host.LoadStatic(&GetValidStaticModule));
    CHECK(host.IsLoaded());
    CHECK(host.IsModuleContract());
    CHECK(host.ActiveGameId() == "static.contract.test");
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
    host.Tick(1.0 / 60.0);
    CHECK(g_static_state.ticks == 1u);
    host.RenderExtract(0.375);
    CHECK(g_static_state.render_extracts == 1u);
    CHECK(g_static_state.last_alpha == doctest::Approx(0.375));
    host.RenderExtract(2.5);
    CHECK(g_static_state.last_alpha == doctest::Approx(1.0));
    REQUIRE(telemetry_events.size() == 1u);
    CHECK(telemetry_events[0].tag == 7u);
    CHECK(telemetry_events[0].delta == 42);

    // Scene reset through EngineServices updates SimRuntime scene arena + fires SceneResetEvent
    u64 reset_gen = 0;
    Str reset_name;
    auto sub_reset = world.EventsBus().Subscribe<SceneResetEvent>([&](const SceneResetEvent& ev) {
        reset_gen = ev.generation;
        reset_name = ev.scene_name;
    });
    host.Services().scene_reset(host.Services().host, "castle_courtyard", true);
    CHECK(reset_gen == 1u);
    CHECK(reset_name == "castle_courtyard");
    CHECK(world.Memory().Telemetry().scene_used == 0u);
    CHECK(world.Memory().Telemetry().scene_committed == 0u);

    host.Unload();
    CHECK(g_static_state.quiesces == 1u);
    CHECK(g_static_state.quiesced_before_unload);
    CHECK(g_static_state.unloads == 1u);
    REQUIRE(unloading_ids.size() == 1u);
    CHECK(unloading_ids[0] == "static.contract.test");
}

TEST_CASE("engine_contract: typed_event_bus_immediate_deferred_and_scoped_lifetime") {
    SimRuntime world;

    struct MemberListener {
        i32 sum = 0;
        void OnEv(const TelemetryPod& ev) { sum += ev.delta; }
    } listener;

    ConnectionGroup group;
    world.EventsBus().ConnectScoped<TelemetryPod, &MemberListener::OnEv>(group, listener);

    i32 lambda_sum = 0;
    {
        auto sub =
            world.EventsBus().Subscribe<TelemetryPod>([&](const TelemetryPod& ev) { lambda_sum += ev.delta * 2; });

        // Immediate trigger delivers synchronously
        world.EventsBus().Trigger<TelemetryPod>(TelemetryPod{1u, 5});
        CHECK(listener.sum == 5);
        CHECK(lambda_sum == 10);

        // Deferred emit waits until flush()
        world.EventsBus().Emit<TelemetryPod>(TelemetryPod{2u, 10});
        CHECK(listener.sum == 5);
        CHECK(lambda_sum == 10);

        world.EventsBus().Flush();
        CHECK(listener.sum == 15);
        CHECK(lambda_sum == 30);
    }

    // Lambda subscription auto-disconnected; member listener still active
    world.EventsBus().Trigger<TelemetryPod>(TelemetryPod{3u, 4});
    CHECK(listener.sum == 19);
    CHECK(lambda_sum == 30);

    // ConnectionGroup disconnect stops member listener
    group.DisconnectAll();
    world.EventsBus().Trigger<TelemetryPod>(TelemetryPod{4u, 99});
    CHECK(listener.sum == 19);

    // Frame lifecycle events fire through begin_frame() / end_frame()
    u64 seen_begin = 0;
    u64 seen_end = 0;
    auto sub_b =
        world.EventsBus().Subscribe<FrameBeginEvent>([&](const FrameBeginEvent& ev) { seen_begin = ev.frame_index; });
    auto sub_e =
        world.EventsBus().Subscribe<FrameEndEvent>([&](const FrameEndEvent& ev) { seen_end = ev.frame_index; });
    world.BeginFrame(1.0 / 60.0);
    world.EndFrame();
    CHECK(seen_begin == 1u);
    CHECK(seen_end == 1u);

    // Destroying EventBus before EventSubscription must be UAF-free
    EventSubscription dangling_guard;
    {
        EventBus local_bus;
        dangling_guard = local_bus.Subscribe<TelemetryPod>([](const TelemetryPod&) {});
        CHECK(dangling_guard.Active());
    }
    CHECK_FALSE(dangling_guard.Active());
    dangling_guard.Reset();
}

TEST_CASE("engine_contract: luau_script_hot_reload_preserves_world_and_rolls_back_on_errors") {
    SimRuntime world;
    LuauHost luau{world, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};

    auto& dmg_pipe = world.Rules().GetOrCreate<LuauRuleContext>("combat_dmg"_id);
    dmg_pipe.AddRule("base"_id, RuleStage::Resolve, 10, [](LuauRuleContext& ctx, bool&) { ctx.value *= 2.0; });

    std::vector<ScriptReloadedEvent> reload_events;
    auto sub_reload = world.EventsBus().Subscribe<ScriptReloadedEvent>(
        [&](const ScriptReloadedEvent& ev) { reload_events.push_back(ev); });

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
    auto init_res = luau.RunStage2Control(mods);
    REQUIRE_MESSAGE(init_res.has_value(), (init_res ? "" : init_res.error().message.c_str()));

    world.Events().Enqueue(LuauNamedEvent{"battle_ping"_id, 7.0});
    world.Tick(1.0 / 60.0);
    CHECK(luau.ActivateOption("battle_mod", "status").value_or("") == "v1_ok");

    LuauRuleContext c1{100.0, "hit", {}};
    REQUIRE(dmg_pipe.Execute(c1));
    CHECK(c1.value == doctest::Approx(230.0)); // (100 + 15) * 2

    // 1. Syntax error rollback: must fail without touching v1 rule, system, or saves.
    auto bad_syntax = luau.ReloadMod("battle_mod", "function broken( return end");
    CHECK_FALSE(bad_syntax.has_value());
    CHECK(luau.ReloadGeneration("battle_mod") == 0u);
    REQUIRE(reload_events.size() == 1u);
    CHECK_FALSE(reload_events.back().succeeded);

    LuauRuleContext c_after_syntax{100.0, "hit", {}};
    REQUIRE(dmg_pipe.Execute(c_after_syntax));
    CHECK(c_after_syntax.value == doctest::Approx(230.0));
    CHECK(luau.ActivateOption("battle_mod", "status").value_or("") == "v1_ok");

    // 2. Runtime error rollback: failing script mutates saves AND registers bogus hooks BEFORE throwing!
    const Str runtime_boom = R"luau(
        saves.set("phase", "CORRUPTED")
        rules.add("combat_dmg", "mod_add", "before", 1, function(v, cancelled)
            return v + 9999, cancelled
        end)
        ui.action { id = "status", label = "Status", on_press = function() return "broken" end }
        error("simulated runtime crash during hot reload")
    )luau";
    auto bad_runtime = luau.ReloadMod("battle_mod", runtime_boom);
    CHECK_FALSE(bad_runtime.has_value());
    CHECK(bad_runtime.error().message.contains("simulated runtime crash"));
    CHECK(luau.ReloadGeneration("battle_mod") == 0u);
    REQUIRE(reload_events.size() == 2u);
    CHECK_FALSE(reload_events.back().succeeded);

    // Verify v1 rule, v1 system, v1 event handler, v1 UI option, and v1 saves are 100% intact!
    LuauRuleContext c_after_rt{100.0, "hit", {}};
    REQUIRE(dmg_pipe.Execute(c_after_rt));
    CHECK(c_after_rt.value == doctest::Approx(230.0));
    CHECK(luau.ActivateOption("battle_mod", "status").value_or("") == "v1_ok");

    world.Events().Enqueue(LuauNamedEvent{"battle_ping"_id, 9.0});
    world.Tick(1.0 / 60.0);

    // 3. Instruction quota exceeded during reload must also roll back cleanly to v1!
    const Str infinite_loop = R"luau(
        saves.set("phase", "INFINITE")
        while true do end
    )luau";
    auto bad_quota = luau.ReloadMod("battle_mod", infinite_loop);
    CHECK_FALSE(bad_quota.has_value());
    CHECK(bad_quota.error().message.contains("quota"));
    CHECK(luau.ReloadGeneration("battle_mod") == 0u);

    // 4. Valid live hot-reload from mounted VFS memory: verifies the higher-priority source wins,
    //    v1 saves were rolled back (not CORRUPTED/INFINITE), and ticks advanced cleanly (2 ticks total),
    //    then upgrades formula to +40!
    const auto to_bytes = [](StrView text) {
        std::vector<byte> out(text.size());
        if (!text.empty()) std::memcpy(out.data(), text.data(), text.size());
        return out;
    };
    constexpr StrView kScriptPath = "mods/battle_mod/scripts/control.luau";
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
    auto shadow_mount = io::MakeMemoryMount({
        {Str(kScriptPath), to_bytes("error('lower priority source must not win')")},
    });
    REQUIRE(shadow_mount.has_value());
    io::Vfs files;
    files.Add(*shadow_mount, 10);
    auto memory_mount = io::MakeMemoryMount({
        {Str(kScriptPath), to_bytes(v2_source)},
    });
    REQUIRE(memory_mount.has_value());
    files.Add(*memory_mount, 20);

    auto missing = luau.ReloadModFromFile("battle_mod", files, "mods/battle_mod/scripts/missing.luau");
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().message.contains("not found"));
    auto directory = luau.ReloadModFromFile("battle_mod", files, "mods/battle_mod/scripts");
    REQUIRE_FALSE(directory.has_value());
    CHECK(directory.error().message.contains("not found"));
    CHECK(luau.ReloadGeneration("battle_mod") == 0u);

    auto ok_reload = luau.ReloadModFromFile("battle_mod", files, kScriptPath);
    REQUIRE_MESSAGE(ok_reload.has_value(), (ok_reload ? "" : ok_reload.error().message.c_str()));
    CHECK(luau.ReloadGeneration("battle_mod") == 1u);
    CHECK(reload_events.back().succeeded);
    CHECK(luau.ActivateOption("battle_mod", "status").value_or("") == "v2_ok");

    LuauRuleContext c_v2{100.0, "hit", {}};
    REQUIRE(dmg_pipe.Execute(c_v2));
    CHECK(c_v2.value == doctest::Approx(280.0)); // (100 + 40) * 2

    // 5. Bounded VFS read rejects scripts above LuauQuotas::max_script_bytes without reloading.
    SimRuntime limited_world;
    LuauHost limited{limited_world, LuauQuotas{usize{16} * 1024 * 1024, 50'000, 32}};
    auto oversized_mount = io::MakeMemoryMount({
        {"mods/oversized/control.luau", to_bytes(Str(33, 'x'))},
    });
    REQUIRE(oversized_mount.has_value());
    files.Add(*oversized_mount);
    auto too_large = limited.ReloadModFromFile("oversized", files, "mods/oversized/control.luau");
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

    SimRuntime world;
    LuauHost luau{world, quotas};

    // Evaluation accepts the exact limit and rejects one byte over before compile or execution.
    CHECK(luau.EvalModChunk("eval_mod", "eval_ok", pad_to_limit("local a = 1")).has_value());
    auto eval_too_large = luau.EvalModChunk("eval_mod", "eval_big", pad_to_limit("local a = 1") + " ");
    REQUIRE_FALSE(eval_too_large.has_value());
    CHECK(eval_too_large.error().message.contains("too large"));

    // Stage 1 data phases accept exact-limit scripts and reject each phase one byte over.
    ModScriptSet data_mod{};
    data_mod.mod_id = "data_mod";
    data_mod.data_luau = pad_to_limit(R"luau(data.extend({{type = "item", id = "quota_item"}}))luau");
    data_mod.data_updates_luau = pad_to_limit(R"luau(data.patch("item", "quota_item", {power = 2}))luau");
    data_mod.data_final_fixes_luau = pad_to_limit(R"luau(data.patch("item", "quota_item", {finalized = true}))luau");
    const std::array<ModScriptSet, 1> data_mods{data_mod};
    auto data_ok = luau.RunStage1Data(data_mods);
    REQUIRE_MESSAGE(data_ok.has_value(), (data_ok ? "" : data_ok.error().message.c_str()));
    const PrototypeRecord* quota_item = luau.Prototypes().find("item", "quota_item");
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
        auto rejected = luau.RunStage1Data(over_mods);
        REQUIRE_FALSE(rejected.has_value());
        CHECK(rejected.error().message.contains("too large"));
    }

    // Stage 2 control accepts the exact limit and rejects one byte over.
    auto& pipe = world.Rules().GetOrCreate<LuauRuleContext>("quota_pipe"_id);
    ModScriptSet live{};
    live.mod_id = "live_mod";
    live.control_luau =
        pad_to_limit(R"luau(rules.add("quota_pipe", "r", "before", 1, function(v) return v + 7 end))luau");
    const std::array<ModScriptSet, 1> live_mods{live};
    auto control_ok = luau.RunStage2Control(live_mods);
    REQUIRE_MESSAGE(control_ok.has_value(), (control_ok ? "" : control_ok.error().message.c_str()));
    LuauRuleContext c1{100.0, "hit", {}};
    REQUIRE(pipe.Execute(c1));
    CHECK(c1.value == doctest::Approx(107.0));

    ModScriptSet over_control{};
    over_control.mod_id = "over_control";
    over_control.control_luau = pad_to_limit(R"luau(saves.set("control", "over"))luau") + " ";
    const std::array<ModScriptSet, 1> over_control_mods{over_control};
    auto control_rejected = luau.RunStage2Control(over_control_mods);
    REQUIRE_FALSE(control_rejected.has_value());
    CHECK(control_rejected.error().message.contains("too large"));

    // Direct reload accepts the exact limit and updates the live rule.
    const Str reload_ok =
        pad_to_limit(R"luau(rules.add("quota_pipe", "r", "before", 1, function(v) return v + 9 end))luau");
    auto reload_accepted = luau.ReloadMod("live_mod", reload_ok);
    REQUIRE_MESSAGE(reload_accepted.has_value(), (reload_accepted ? "" : reload_accepted.error().message.c_str()));
    CHECK(luau.ReloadGeneration("live_mod") == 1u);
    LuauRuleContext c2{100.0, "hit", {}};
    REQUIRE(pipe.Execute(c2));
    CHECK(c2.value == doctest::Approx(109.0));

    // An oversized, syntactically invalid reload fails on size before parsing and preserves the live rule.
    const Str reload_too_big =
        pad_to_limit(R"luau(rules.add("quota_pipe", "r", "before", 1, function(v) return v + 9999 end) error()luau") +
        " ";
    auto reload_rejected = luau.ReloadMod("live_mod", reload_too_big);
    REQUIRE_FALSE(reload_rejected.has_value());
    CHECK(reload_rejected.error().message.contains("too large"));
    CHECK(luau.ReloadGeneration("live_mod") == 1u);
    LuauRuleContext c3{100.0, "hit", {}};
    REQUIRE(pipe.Execute(c3));
    CHECK(c3.value == doctest::Approx(109.0));
}

struct PlayStorageState {
    u32 magic;
    u32 ticks;
};

constexpr u32 kPlayStorageMagic = 0x504C5931u;

PlayStorageState* PlayStorage(const EngineServices* services) {
    return static_cast<PlayStorageState*>(
        services->instance_storage(services->host, sizeof(PlayStorageState), alignof(PlayStorageState)));
}

bool PlayLoad(const EngineServices* services, bool) {
    if (!engine_supports_play(services)) return false;
    PlayStorageState* state = PlayStorage(services);
    if (state == nullptr || state->magic != 0u || state->ticks != 0u) return false;
    state->magic = kPlayStorageMagic;
    if (PlayStorage(services) != state) return false;

    // Activation callbacks run before the module is fully loaded and cannot present yet.
    const EngineDrawList activation_draw{{0.0f, 0.0f, 0.0f, 1.0f}, nullptr, 0u};
    return !services->draw_2d(services->host, &activation_draw);
}

void PlayTick(const EngineServices* services, f64) {
    if (PlayStorageState* state = PlayStorage(services)) ++state->ticks;
}

void PlayUnload(const EngineServices* services, bool) {
    PlayStorageState* state = PlayStorage(services);
    const EngineDrawList empty_draw{{0.0f, 0.0f, 0.0f, 1.0f}, nullptr, 0u};
    CHECK_FALSE(services->draw_2d(services->host, &empty_draw));
    REQUIRE(state != nullptr);
    CHECK(state->magic == kPlayStorageMagic);
}

const GameModuleApi* GetPlayModule() {
    static const GameModuleApi api{
        ENGINE_CONTRACT_ABI_VERSION,
        static_cast<u32>(sizeof(GameModuleApi)),
        1u,
        ENGINE_GAME_MODULE_FLAG_NONE,
        "play.storage.fixture",
        "1.0.0",
        &PlayLoad,
        nullptr,
        &PlayUnload,
        &PlayTick,
        nullptr,
        nullptr,
        nullptr,
    };
    return &api;
}

TEST_CASE("engine_contract: play_services_prefix_compatibility_and_tail_probes") {
    SimRuntime world;
    GameHost host{world};
    const EngineServices& host_svc = host.Services();
    CHECK(engine_supports_play(&host_svc));
    CHECK_FALSE(engine_supports_play(nullptr));

    EngineServices minimal_prefix = host_svc;
    minimal_prefix.struct_size = static_cast<u32>(offsetof(EngineServices, instance_storage));
    CHECK(engine_validate_services_abi(&minimal_prefix));
    CHECK_FALSE(engine_supports_play(&minimal_prefix));
    minimal_prefix.struct_size -= 1u;
    CHECK_FALSE(engine_validate_services_abi(&minimal_prefix));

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
    SimRuntime world_a;
    SimRuntime world_b;
    GameHost host_a{world_a};
    GameHost host_b{world_b};
    const auto request = [](const EngineServices& svc, usize size, usize alignment) {
        return svc.instance_storage(svc.host, size, alignment);
    };
    CHECK(request(host_a.Services(), sizeof(PlayStorageState), alignof(PlayStorageState)) == nullptr);
    REQUIRE(host_a.LoadStatic(&GetPlayModule));
    REQUIRE(host_b.LoadStatic(&GetPlayModule));
    const EngineServices& svc_a = host_a.Services();
    const EngineServices& svc_b = host_b.Services();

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

    host_a.Tick(1.0 / 60.0);
    host_a.Tick(1.0 / 60.0);
    host_b.Tick(1.0 / 60.0);
    CHECK(state_a->ticks == 2u);
    CHECK(state_b->ticks == 1u);

    host_a.Unload();
    CHECK_FALSE(host_a.IsLoaded());
    CHECK(request(svc_a, sizeof(PlayStorageState), alignof(PlayStorageState)) == nullptr);
    CHECK(host_b.IsLoaded());
    host_b.Tick(1.0 / 60.0);
    CHECK(state_b->ticks == 2u);

    REQUIRE(host_a.LoadStatic(&GetPlayModule));
    REQUIRE(PlayStorage(&svc_a) != nullptr);
    CHECK(PlayStorage(&svc_a)->ticks == 0u);
    CHECK(state_b->ticks == 2u);
    host_a.Unload();
    host_b.Unload();
}

TEST_CASE("engine_contract: play_input_and_copied_draws_reject_invalid_data") {
    SimRuntime world;
    GameHost host{world};
    auto& bridge = world.Bridge();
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
    const EngineServices& svc = host.Services();
    CHECK(svc.instance_storage(svc.host, sizeof(PlayStorageState), alignof(PlayStorageState)) == nullptr);
    CHECK_FALSE(svc.draw_2d(svc.host, &list));
    REQUIRE(host.LoadStatic(&GetPlayModule));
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
    host.Unload();
    CHECK(svc.instance_storage(svc.host, sizeof(PlayStorageState), alignof(PlayStorageState)) == nullptr);
    CHECK_FALSE(svc.draw_2d(svc.host, &list));
    check_unchanged();

    SimRuntime bare_world;
    bare_world.Bridge().width = 0u;
    bare_world.Bridge().height = 0u;
    GameHost bare_host{bare_world};
    REQUIRE(bare_host.LoadStatic(&GetPlayModule));
    EngineGameInput none{};
    REQUIRE(bare_host.Services().read_input(bare_host.Services().host, &none));
    CHECK(none.width == 0u);
    CHECK(none.height == 0u);
    CHECK_FALSE(bare_host.Services().draw_2d(bare_host.Services().host, &list));
}

TEST_CASE("engine_contract: render_audio_vfs_ui_subtables_and_probes") {
    SimRuntime world;
    GameHost host{world};
    auto& bridge = world.Bridge();
    bridge.vfs_provider.context = nullptr;
    bridge.vfs_provider.stat_file = [](void*, cstr path, u64* out_size, bool* out_dir, bool* out_exists) {
        const bool found = StrView{path} == "areas/test.bin";
        if (out_exists) *out_exists = found;
        if (out_size) *out_size = found ? 4u : 0u;
        if (out_dir) *out_dir = false;
        return true;
    };
    bridge.vfs_provider.read_file = [](void*, cstr path, u8* out, usize cap, usize* out_size) {
        if (StrView{path} != "areas/test.bin" || !out_size) return false;
        *out_size = 4u;
        if (cap < 4u || !out) return false;
        out[0] = 1u;
        out[1] = 2u;
        out[2] = 3u;
        out[3] = 4u;
        return true;
    };

    const EngineServices& svc = host.Services();
    CHECK(engine_supports_render(&svc));
    CHECK(engine_supports_audio(&svc));
    CHECK(engine_supports_vfs(&svc));
    CHECK(engine_supports_ui(&svc));

    // Prefix compatibility: a host without the new sub-tables still validates the core ABI.
    EngineServices legacy = svc;
    legacy.struct_size = static_cast<u32>(offsetof(EngineServices, render));
    CHECK(engine_validate_services_abi(&legacy));
    CHECK_FALSE(engine_supports_render(&legacy));
    CHECK_FALSE(engine_supports_audio(&legacy));
    CHECK_FALSE(engine_supports_vfs(&legacy));
    CHECK_FALSE(engine_supports_ui(&legacy));

    // Missing capability bits fail probes individually.
    EngineServices no_render = svc;
    no_render.capability_flags &= ~ENGINE_SERVICE_CAP_RENDER;
    CHECK_FALSE(engine_supports_render(&no_render));
    CHECK(engine_supports_audio(&no_render));

    EngineServices null_ui = svc;
    null_ui.ui = nullptr;
    CHECK_FALSE(engine_supports_ui(&null_ui));

    REQUIRE(host.LoadStatic(&GetPlayModule));

    // Render camera, texture copy isolation, mesh, sprite.
    const EngineCamera cam{
        {1.0f, 2.0f, 3.0f}, {0.5f, 0.0f, 0.7f}, {0.0f, 0.0f, 0.0f, 1.0f}, 14.0f, 1.6f, 0.1f, 300.0f, 2u, true};
    REQUIRE(svc.render->set_camera(svc.host, &cam));
    CHECK(bridge.frame.camera.active);
    CHECK(bridge.frame.camera.cut_epoch == 2u);
    CHECK(bridge.frame.camera.allow_widescreen);

    u8 px[16] = {255u, 0u, 0u, 255u, 0u, 255u, 0u, 255u, 0u, 0u, 255u, 255u, 255u, 255u, 255u, 255u};
    const EngineTexture tex{77u, 2u, 2u, px, sizeof(px), true};
    REQUIRE(svc.render->upload_texture(svc.host, &tex));
    px[0] = 0u;
    REQUIRE(bridge.frame.textures.size() == 1u);
    CHECK(std::to_integer<u8>(bridge.frame.textures[0].rgba8[0]) == 255u);

    EngineCamera bad_cam = cam;
    bad_cam.far_plane = 0.05f;
    CHECK_FALSE(svc.render->set_camera(svc.host, &bad_cam));

    const EngineSprite sp{{0.0f, 1.0f, 2.0f},
                          {1.5f, 2.0f},
                          {0.5f, 1.0f},
                          {0.0f, 0.0f},
                          {1.0f, 1.0f},
                          {1.0f, 1.0f, 1.0f, 1.0f},
                          77u,
                          0u,
                          2u,
                          ENGINE_BLEND_ALPHA,
                          true,
                          false,
                          true,
                          false,
                          false};
    REQUIRE(svc.render->draw_sprites(svc.host, &sp, 1u));
    CHECK(bridge.frame.world_sprites.size() == 1u);

    // Audio command + PCM copy.
    REQUIRE(svc.audio->play_music(svc.host, 5u, 0.8f, true));
    const i16 pcm[4] = {100, -100, 200, -200};
    REQUIRE(svc.audio->submit_pcm(svc.host, pcm, 2u, 48000u));
    CHECK(bridge.frame.audio_commands.size() == 1u);
    CHECK(bridge.frame.pcm_buffer.size() == 4u);
    CHECK(bridge.frame.pcm_sample_rate == 48000u);

    // VFS stat + read.
    EngineFileInfo info{};
    REQUIRE(svc.vfs->stat_file(svc.host, "areas/test.bin", &info));
    CHECK(info.exists);
    CHECK(info.size == 4u);
    u8 buf[4]{};
    usize got = 0u;
    REQUIRE(svc.vfs->read_file(svc.host, "areas/test.bin", buf, sizeof(buf), &got));
    CHECK(got == 4u);
    CHECK(buf[3] == 4u);

    // UI binding + notification + rumble.
    REQUIRE(svc.ui->show_screen(svc.host, "hud"));
    EngineUIValue val{};
    val.kind = ENGINE_UI_INT;
    val.integer = 42;
    REQUIRE(svc.ui->set_value(svc.host, "party.hp", &val));
    REQUIRE(svc.ui->notify(svc.host, 1u, "Saved", "Slot 1", 2.0f));
    const EngineRumble pulse{0.5f, 0.25f, 120u};
    REQUIRE(svc.ui->rumble(svc.host, &pulse));
    CHECK(bridge.frame.ui_commands.show_screens.size() == 1u);
    CHECK(bridge.frame.ui_commands.bindings.size() == 1u);
    CHECK(bridge.frame.ui_commands.notifications.size() == 1u);
    CHECK(bridge.frame.rumble.duration_ms == 120u);

    host.Unload();
}

TEST_CASE("engine_contract: v1_0_compat_and_v1_1_extensions") {
    SimRuntime world;
    GameHost host{world};
    auto& bridge = world.Bridge();

    // 1. v1.0 GameModuleApi (struct_size == offsetof(GameModuleApi, reload_mods)) must validate and load cleanly.
    static const GameModuleApi v10_module = [] {
        GameModuleApi api{};
        api.abi_version = ENGINE_CONTRACT_ABI_VERSION;
        api.struct_size = static_cast<u32>(offsetof(GameModuleApi, reload_mods));
        api.state_schema_version = 1u;
        api.flags = ENGINE_GAME_MODULE_FLAG_NONE;
        api.game_id = "compat.v1_0.module";
        api.game_version = "1.0.0";
        api.on_load = &PlayLoad;
        api.on_unload = &PlayUnload;
        api.on_tick = &PlayTick;
        return api;
    }();
    CHECK(engine_validate_game_module_abi(&v10_module));
    CHECK_FALSE(engine_module_supports_reload_mods(&v10_module));
    CHECK_FALSE(engine_module_supports_query_domain_json(&v10_module));
    CHECK_FALSE(engine_module_supports_exec_dev_command(&v10_module));

    REQUIRE(host.LoadStatic([]() -> const GameModuleApi* { return &v10_module; }));
    Str reply;
    CHECK_FALSE(host.ReloadMods({}));
    CHECK_FALSE(host.QueryDomainJson("party", reply));
    CHECK_FALSE(host.ExecDevCommand("ping", reply));

    // 2. v1.0 EngineRender & EngineAudio sub-tables validate cleanly and safely guard v1.1 tail calls.
    EngineRender v10_render = *host.Services().render;
    v10_render.struct_size = static_cast<u32>(offsetof(EngineRender, create_mesh));
    EngineAudio v10_audio = *host.Services().audio;
    v10_audio.struct_size = static_cast<u32>(offsetof(EngineAudio, set_voice_params));
    EngineServices v10_svc = host.Services();
    v10_svc.render = &v10_render;
    v10_svc.audio = &v10_audio;
    CHECK(engine_supports_render(&v10_svc));
    CHECK(engine_supports_audio(&v10_svc));
    const contract::HostServices v10_view{&v10_svc};
    const EngineMesh empty_mesh{};
    CHECK(v10_view.Render().CreateMesh(empty_mesh) == 0u);
    CHECK_FALSE(v10_view.Render().CaptureBackdrop(1u));
    CHECK_FALSE(v10_view.Audio().SetVoiceParams(1u, 1.0f, 1.0f, 0.0f));
    CHECK_FALSE(v10_view.Audio().AttachSynth("test", nullptr, nullptr));

    // 3. v1.1 Render: R8_INDEXED texture, overbright [0, 16] Gouraud color, scissor, retained mesh, backdrop capture.
    const contract::HostServices v11_view{&host.Services()};
    u8 idx_pixels[8] = {0u, 1u, 2u, 0u, 3u, 4u, 5u, 0u}; // 3x2 R8_INDEXED with 4-byte row pitch align
    EngineTexture idx_tex{};
    idx_tex.id = 900u;
    idx_tex.width = 3u;
    idx_tex.height = 2u;
    idx_tex.rgba8 = idx_pixels;
    idx_tex.byte_count = sizeof(idx_pixels);
    idx_tex.nearest = true;
    idx_tex.format = ENGINE_TEXTURE_FORMAT_R8_INDEXED;
    idx_tex.row_pitch_align = 4u;
    REQUIRE(v11_view.Render().UploadTexture(idx_tex));
    REQUIRE(bridge.frame.textures.size() == 1u);
    CHECK(bridge.frame.textures[0].format == ENGINE_TEXTURE_FORMAT_R8_INDEXED);
    CHECK(bridge.frame.textures[0].row_pitch_align == 4u);

    const EngineVertex overbright_verts[3] = {
        {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {2.0f, 4.0f, 16.0f, 1.0f}, {0.0f, 1.0f, 0.0f}},
        {{1.0f, 0.0f, 0.0f}, {1.0f, 0.0f}, {1.5f, 1.5f, 1.5f, 1.0f}, {0.0f, 1.0f, 0.0f}},
        {{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f}, {0.5f, 0.5f, 0.5f, 1.0f}, {0.0f, 1.0f, 0.0f}},
    };
    const u32 mesh_indices[3] = {0u, 1u, 2u};
    EngineMesh v11_mesh{};
    v11_mesh.vertices = overbright_verts;
    v11_mesh.vertex_count = 3u;
    v11_mesh.indices = mesh_indices;
    v11_mesh.index_count = 3u;
    v11_mesh.texture_id = 900u;
    v11_mesh.palette_id = 42u;
    v11_mesh.palette_row = 3u;
    v11_mesh.abr_mode = 1u;
    v11_mesh.semi_transparent = true;
    v11_mesh.scissor = {10, 20, 300, 200, true};
    REQUIRE(v11_view.Render().DrawMeshes(&v11_mesh, 1u));
    REQUIRE(bridge.frame.world_meshes.size() == 1u);
    CHECK(bridge.frame.world_meshes[0].palette_id == 42u);
    CHECK(bridge.frame.world_meshes[0].palette_row == 3u);
    CHECK(bridge.frame.world_meshes[0].abr_mode == 1u);
    CHECK(bridge.frame.world_meshes[0].semi_transparent);
    CHECK(bridge.frame.world_meshes[0].scissor.enabled);
    CHECK(bridge.frame.world_meshes[0].scissor.w == 300);

    // Reject color > 16.0f.
    EngineVertex too_bright = overbright_verts[0];
    too_bright.color.r = 16.5f;
    EngineMesh bad_mesh = v11_mesh;
    bad_mesh.vertices = &too_bright;
    bad_mesh.vertex_count = 1u;
    bad_mesh.index_count = 0u;
    bad_mesh.indices = nullptr;
    CHECK_FALSE(v11_view.Render().DrawMeshes(&bad_mesh, 1u));

    const u64 mesh_handle = v11_view.Render().CreateMesh(v11_mesh);
    REQUIRE(mesh_handle != 0u);
    EngineRetainedMeshDraw draw_cmd{};
    draw_cmd.mesh_handle = mesh_handle;
    draw_cmd.transform[0] = draw_cmd.transform[5] = draw_cmd.transform[10] = draw_cmd.transform[15] = 1.0f;
    draw_cmd.palette_id = 42u;
    draw_cmd.palette_row = 5u;
    draw_cmd.layer = 2u;
    REQUIRE(v11_view.Render().DrawRetainedMeshes(&draw_cmd, 1u));
    REQUIRE(bridge.frame.retained_mesh_draws.size() == 1u);
    CHECK(bridge.frame.retained_mesh_draws[0].mesh_handle == mesh_handle);
    REQUIRE(v11_view.Render().CaptureBackdrop(777u));
    REQUIRE(bridge.frame.backdrop_captures.size() == 1u);
    CHECK(bridge.frame.backdrop_captures[0] == 777u);
    v11_view.Render().DestroyMesh(mesh_handle);
    CHECK(bridge.retained_meshes.empty());
    CHECK(bridge.retired_mesh_ids.empty());

    bridge.track_retired_meshes = true;
    const u64 tracked_handle = v11_view.Render().CreateMesh(v11_mesh);
    REQUIRE(tracked_handle != 0u);
    CHECK(bridge.retained_meshes.contains(tracked_handle));
    v11_view.Render().DestroyMesh(tracked_handle);
    CHECK_FALSE(bridge.retained_meshes.contains(tracked_handle));
    REQUIRE(bridge.retired_mesh_ids.size() == 1u);
    CHECK(bridge.retired_mesh_ids[0] == tracked_handle);
    bridge.retired_mesh_ids.clear();
    bridge.track_retired_meshes = false;

    // 4. v1.1 Audio & Video & Input.
    const EngineVec3 voice_pos{1.0f, 2.0f, 3.0f};
    REQUIRE(v11_view.Audio().SetVoiceParams(11u, 0.75f, 1.25f, -0.5f, &voice_pos, true));
    const auto dummy_synth = +[](void*, f32*, u32, u32, u32) {};
    REQUIRE(v11_view.Audio().AttachSynth("spu", dummy_synth, nullptr));
    CHECK(bridge.frame.audio_synths.size() == 1u);

    bridge.video_provider.open = [](void*, contract::StrView path) -> u64 {
        return StrView{path.utf8, path.size} == "movies/intro.webm" ? 55u : 0u;
    };
    bridge.video_provider.read_frame = [](void*, u64 handle, contract::VideoFrame* out) -> bool {
        if (handle != 55u || !out) return false;
        out->width = 320u;
        out->height = 240u;
        out->pts_seconds = 0.033;
        out->end_of_stream = false;
        return true;
    };
    bridge.video_provider.close = [](void*, u64) {};
    REQUIRE(v11_view.Video().Available());
    const u64 vid = v11_view.Video().Open({"movies/intro.webm", 17u});
    REQUIRE(vid == 55u);
    EngineVideoFrame frame{};
    REQUIRE(v11_view.Video().ReadFrame(vid, &frame));
    CHECK(frame.width == 320u);
    v11_view.Video().Close(vid);

    bridge.input.look_x = 0.25f;
    bridge.input.look_y = -0.5f;
    bridge.input.trigger_l = 0.8f;
    bridge.input.trigger_r = 0.4f;
    bridge.input.released_mask = ENGINE_INPUT_CANCEL;
    bridge.input.repeated_mask = ENGINE_INPUT_UP;
    bridge.input.actions.push_back({("dash"_id).hash, 1.0f, true, true, false, false});
    EngineGameInput in_v11{};
    REQUIRE(v11_view.Presentation().ReadInput(&in_v11));
    CHECK(in_v11.look_x == doctest::Approx(0.25f));
    CHECK(in_v11.trigger_l == doctest::Approx(0.8f));
    CHECK(in_v11.released_mask == ENGINE_INPUT_CANCEL);
    CHECK(in_v11.repeated_mask == ENGINE_INPUT_UP);
    REQUIRE(in_v11.action_count == 1u);
    CHECK(in_v11.actions[0].action_id == ("dash"_id).hash);

    host.Unload();

    // 5. v1.1 GameModuleApi callbacks.
    static const GameModuleApi v11_module = [] {
        GameModuleApi api{};
        api.abi_version = ENGINE_CONTRACT_ABI_VERSION;
        api.struct_size = static_cast<u32>(sizeof(GameModuleApi));
        api.state_schema_version = 1u;
        api.flags = ENGINE_GAME_MODULE_FLAG_NONE;
        api.game_id = "compat.v1_1.module";
        api.game_version = "1.1.0";
        api.on_load = &PlayLoad;
        api.on_unload = &PlayUnload;
        api.on_tick = &PlayTick;
        api.reload_mods = [](const EngineServices*, const EngineStrView* paths, usize count) -> bool {
            return count == 1u && paths != nullptr && StrView{paths[0].utf8, paths[0].size} == "mods/a.zip";
        };
        api.query_domain_json = [](const EngineServices*, EngineStrView domain, char* out, usize cap,
                                   usize* out_size) -> bool {
            if (!out_size || StrView{domain.utf8, domain.size} != "party") return false;
            constexpr StrView kJson = "{\"hp\":100}";
            *out_size = kJson.size();
            if (cap < kJson.size() || !out) return true;
            std::memcpy(out, kJson.data(), kJson.size());
            return true;
        };
        api.exec_dev_command = [](const EngineServices*, EngineStrView cmd, char* out, usize cap,
                                  usize* out_size) -> bool {
            if (!out_size || StrView{cmd.utf8, cmd.size} != "ping") return false;
            constexpr StrView kPong = "pong";
            *out_size = kPong.size();
            if (cap < kPong.size() || !out) return true;
            std::memcpy(out, kPong.data(), kPong.size());
            return true;
        };
        return api;
    }();
    REQUIRE(host.LoadStatic([]() -> const GameModuleApi* { return &v11_module; }));
    const std::array<StrView, 1> mod_list{"mods/a.zip"};
    CHECK(host.ReloadMods(mod_list));
    Str json_out;
    REQUIRE(host.QueryDomainJson("party", json_out));
    CHECK(json_out == "{\"hp\":100}");
    Str dev_out;
    REQUIRE(host.ExecDevCommand("ping", dev_out));
    CHECK(dev_out == "pong");
    host.Unload();
}

TEST_CASE("engine_contract: bounded_texture_and_palette_cache_eviction_and_reupload") {
    SimRuntime world;
    GameHost host{world};
    auto& bridge = world.Bridge();
    bridge.texture_cache.max_entries = 4u;
    bridge.texture_cache.max_bytes = 64u;
    bridge.palette_cache.max_entries = 3u;

    REQUIRE(host.LoadStatic(&GetPlayModule));
    const contract::HostServices svc{&host.Services()};
    const std::array<u8, 16> px_a{1u, 2u, 3u, 255u, 1u, 2u, 3u, 255u, 1u, 2u, 3u, 255u, 1u, 2u, 3u, 255u};
    const std::array<u8, 16> px_b{9u, 8u, 7u, 255u, 9u, 8u, 7u, 255u, 9u, 8u, 7u, 255u, 9u, 8u, 7u, 255u};
    const auto upload = [&](u64 id, const std::array<u8, 16>& px) {
        const EngineTexture tex{id, 2u, 2u, px.data(), px.size(), true};
        return svc.Render().UploadTexture(tex);
    };

    REQUIRE(upload(1u, px_a));
    REQUIRE(upload(2u, px_a));
    REQUIRE(upload(3u, px_a));
    REQUIRE(upload(4u, px_a));
    CHECK(bridge.frame.textures.size() == 4u);
    CHECK(bridge.texture_cache.bytes_used == 64u);

    // Drawing texture 1 promotes it to MRU so uploading texture 5 evicts texture 2 instead of 1.
    const EngineSprite sp{{0.0f, 0.0f, 0.0f},
                          {1.0f, 1.0f},
                          {0.5f, 0.5f},
                          {0.0f, 0.0f},
                          {1.0f, 1.0f},
                          {1.0f, 1.0f, 1.0f, 1.0f},
                          1u,
                          0u,
                          1u,
                          ENGINE_BLEND_ALPHA,
                          false,
                          false,
                          false,
                          false,
                          false};
    REQUIRE(svc.Render().DrawSprites(&sp, 1u));
    REQUIRE(upload(5u, px_b));
    CHECK(bridge.frame.textures.size() == 4u);
    CHECK(bridge.texture_cache.by_id.contains(1u));
    CHECK_FALSE(bridge.texture_cache.by_id.contains(2u));
    CHECK(bridge.texture_cache.by_id.contains(5u));
    CHECK(bridge.texture_cache.bytes_used == 64u);

    // Re-uploading evicted texture 2 succeeds cleanly and evicts texture 3 (the new LRU tail).
    REQUIRE(upload(2u, px_b));
    CHECK(bridge.frame.textures.size() == 4u);
    CHECK(bridge.texture_cache.by_id.contains(2u));
    CHECK_FALSE(bridge.texture_cache.by_id.contains(3u));
    const auto idx2 = bridge.texture_cache.by_id.at(2u);
    CHECK(std::to_integer<u8>(bridge.frame.textures[idx2].rgba8[0]) == 9u);
    const u64 rev2_before = bridge.frame.textures[idx2].revision;

    // Identical re-upload skips revision bump (zero GPU re-upload churn) and promotes to MRU.
    REQUIRE(upload(2u, px_b));
    CHECK(bridge.frame.textures[bridge.texture_cache.by_id.at(2u)].revision == rev2_before);

    // Resizing an existing ID to a larger payload evicts older entries to stay within max_bytes.
    std::array<u8, 36> px_big{};
    px_big.fill(7u);
    const EngineTexture big_tex{2u, 3u, 3u, px_big.data(), px_big.size(), true};
    REQUIRE(svc.Render().UploadTexture(big_tex));
    REQUIRE(bridge.texture_cache.by_id.contains(2u));
    const auto big_idx = bridge.texture_cache.by_id.at(2u);
    CHECK(bridge.frame.textures[big_idx].width == 3u);
    CHECK(bridge.frame.textures[big_idx].height == 3u);
    CHECK(bridge.frame.textures[big_idx].revision == rev2_before + 1u);
    CHECK(bridge.texture_cache.bytes_used <= bridge.texture_cache.max_bytes);

    // Palette cache stays bounded to max_entries and evicts LRU tail.
    const std::array<u32, 2> pal{0xffffffffu, 0xff0000ffu};
    REQUIRE(svc.Render().SetPalette(10u, pal.data(), pal.size()));
    REQUIRE(svc.Render().SetPalette(20u, pal.data(), pal.size()));
    REQUIRE(svc.Render().SetPalette(30u, pal.data(), pal.size()));
    REQUIRE(svc.Render().SetPalette(40u, pal.data(), pal.size()));
    CHECK(bridge.frame.palettes.size() == 3u);
    CHECK_FALSE(bridge.palette_cache.by_id.contains(10u));
    CHECK(bridge.palette_cache.by_id.contains(40u));

    host.Unload();
}

TEST_CASE("engine_contract: texture_upload_rejects_pitch_rounding_and_64bit_mul_overflow") {
    SimRuntime world;
    GameHost host{world};
    REQUIRE(host.LoadStatic(&GetPlayModule));
    const contract::HostServices svc{&host.Services()};
    const std::array<u8, 64> dummy{};

    // 64-bit multiplication wraparound: (0x80000000 * 4) * 0x80000000 == 2^64 == 0 (mod 2^64).
    EngineTexture wrap_zero{};
    wrap_zero.id = 1001u;
    wrap_zero.width = 0x80000000u;
    wrap_zero.height = 0x80000000u;
    wrap_zero.rgba8 = dummy.data();
    wrap_zero.byte_count = 0u;
    wrap_zero.format = ENGINE_TEXTURE_FORMAT_RGBA8;
    CHECK_FALSE(svc.Render().UploadTexture(wrap_zero));

    // 64-bit multiplication wraparound to small non-zero value.
    EngineTexture wrap_small{};
    wrap_small.id = 1002u;
    wrap_small.width = 0x80000001u;
    wrap_small.height = 0x80000000u;
    wrap_small.rgba8 = dummy.data();
    wrap_small.byte_count = 0u;
    wrap_small.format = ENGINE_TEXTURE_FORMAT_RGBA8;
    CHECK_FALSE(svc.Render().UploadTexture(wrap_small));

    // Pitch alignment rounding pushes row size over kMaxTextureBytes (256 MiB).
    EngineTexture pitch_over{};
    pitch_over.id = 1003u;
    pitch_over.width = 0x10000000u; // 256M * 1 bpp = 256 MiB; +1 byte with align > 1 exceeds cap.
    pitch_over.height = 1u;
    pitch_over.rgba8 = dummy.data();
    pitch_over.byte_count = 64u;
    pitch_over.format = ENGINE_TEXTURE_FORMAT_R8_INDEXED;
    pitch_over.row_pitch_align = 256u;
    pitch_over.width = 0x10000001u;
    CHECK_FALSE(svc.Render().UploadTexture(pitch_over));

    // Valid aligned R8_INDEXED upload succeeds cleanly (width=5, align=4 -> row=8, height=2 -> 16 bytes).
    EngineTexture valid_aligned{};
    valid_aligned.id = 1004u;
    valid_aligned.width = 5u;
    valid_aligned.height = 2u;
    valid_aligned.rgba8 = dummy.data();
    valid_aligned.byte_count = 16u;
    valid_aligned.format = ENGINE_TEXTURE_FORMAT_R8_INDEXED;
    valid_aligned.row_pitch_align = 4u;
    CHECK(svc.Render().UploadTexture(valid_aligned));

    host.Unload();
}

TEST_CASE("engine_contract: exec_dev_command_executes_exactly_once_on_oversized_reply") {
    struct CounterState {
        u32 invocations = 0u;
    };
    static CounterState g_counter{};
    g_counter = {};

    static const GameModuleApi stateful_cmd_module = [] {
        GameModuleApi api{};
        api.abi_version = ENGINE_CONTRACT_ABI_VERSION;
        api.struct_size = static_cast<u32>(sizeof(GameModuleApi));
        api.state_schema_version = 1u;
        api.flags = ENGINE_GAME_MODULE_FLAG_NONE;
        api.game_id = "stateful.cmd.once";
        api.game_version = "1.0.0";
        api.on_load = [](const EngineServices* services, bool) -> bool {
            return engine_validate_services_abi(services);
        };
        api.exec_dev_command = [](const EngineServices*, EngineStrView cmd, char* out, usize cap,
                                  usize* out_size) -> bool {
            if (!out_size) return false;
            const StrView text{cmd.utf8, cmd.size};
            ++g_counter.invocations;
            if (text == "inc_8k") {
                constexpr usize kSize = 8192u;
                *out_size = kSize;
                if (cap < kSize || !out) return true;
                std::memset(out, 'A', kSize);
                return true;
            }
            if (text == "inc_huge") {
                constexpr usize kHuge = 131072u;
                *out_size = kHuge;
                if (cap < kHuge || !out) return true;
                std::memset(out, 'B', kHuge);
                return true;
            }
            return false;
        };
        return api;
    }();

    SimRuntime world;
    GameHost host{world};
    REQUIRE(host.LoadStatic([]() -> const GameModuleApi* { return &stateful_cmd_module; }));

    // 8 KiB reply (larger than the legacy 4 KiB query buffer) succeeds in a single invocation.
    Str reply{};
    REQUIRE(host.ExecDevCommand("inc_8k", reply));
    CHECK(reply.size() == 8192u);
    CHECK(reply.front() == 'A');
    CHECK(reply.back() == 'A');
    CHECK(g_counter.invocations == 1u);

    // 128 KiB oversized reply must fail cleanly WITHOUT re-invoking the command a second time.
    Str huge_reply{};
    CHECK_FALSE(host.ExecDevCommand("inc_huge", huge_reply));
    CHECK(huge_reply.empty());
    CHECK(g_counter.invocations == 2u);

    host.Unload();
}

} // namespace
