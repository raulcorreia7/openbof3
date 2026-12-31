#include <engine/core/crash_report.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <limits>
#include <tuple>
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
    u32 loads = 0, quiesces = 0, unloads = 0, ticks = 0, render_extracts = 0;
    f64 last_alpha = -1.0;
    bool quiesced_before_unload = false, frame_ok = false, scene_ok = false, tlsf_ok = false, tel_ok = false,
         pod_ok = false;
};
StaticModuleState g_static{};

bool StaticModLoad(const EngineServices* s, bool) {
    if (!engine_validate_services_abi(s)) return false;
    ++g_static.loads;
    void* f = s->frame_alloc(s->host, 256u, 32u);
    void* sc = s->scene_alloc(s->host, 512u, 64u);
    g_static.frame_ok = (f != nullptr && (reinterpret_cast<uptr>(f) % 32u) == 0u);
    g_static.scene_ok = (sc != nullptr && (reinterpret_cast<uptr>(sc) % 64u) == 0u);
    if (void* t = s->tlsf_alloc(s->host, 1024u, 64u)) {
        std::memset(t, 0x3C, 1024u);
        s->tlsf_free(s->host, t);
        g_static.tlsf_ok = true;
    }
    EngineMemoryTelemetry mt{};
    g_static.tel_ok = s->memory_telemetry(s->host, &mt) && mt.frame_used > 0u;
    g_static.pod_ok = ServiceEmitPod(s, kTelemetryPodId, TelemetryPod{7u, 42});
    ServiceLog(s, LogChannel::Game, LogLevel::Info, "static module loaded", __FILE__, __LINE__);
    return true;
}

const GameModuleApi kValidStatic{ENGINE_CONTRACT_ABI_VERSION,
                                 static_cast<u32>(sizeof(GameModuleApi)),
                                 1u,
                                 ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER |
                                     ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT,
                                 "static.contract.test",
                                 "1.0.0",
                                 &StaticModLoad,
                                 +[](const EngineServices*, bool) {
                                     ++g_static.quiesces;
                                     g_static.quiesced_before_unload = (g_static.unloads == 0u);
                                 },
                                 +[](const EngineServices*, bool) { ++g_static.unloads; },
                                 +[](const EngineServices*, f64) { ++g_static.ticks; },
                                 +[](const EngineServices*, f64 a) {
                                     ++g_static.render_extracts;
                                     g_static.last_alpha = a;
                                 },
                                 nullptr,
                                 nullptr};

const GameModuleApi kWrongAbi{ENGINE_CONTRACT_ABI_VERSION + 99u,
                              static_cast<u32>(sizeof(GameModuleApi)),
                              1u,
                              ENGINE_GAME_MODULE_FLAG_NONE,
                              "bad.abi",
                              "0.0.0",
                              &StaticModLoad,
                              nullptr,
                              nullptr,
                              nullptr,
                              nullptr,
                              nullptr,
                              nullptr};
const GameModuleApi kTruncSize{ENGINE_CONTRACT_ABI_VERSION,
                               16u,
                               1u,
                               ENGINE_GAME_MODULE_FLAG_NONE,
                               "bad.size",
                               "0.0.0",
                               &StaticModLoad,
                               nullptr,
                               nullptr,
                               nullptr,
                               nullptr,
                               nullptr,
                               nullptr};

struct PlayStorageState {
    u32 magic, ticks;
};
constexpr u32 kPlayMagic = 0x504C5931u;
PlayStorageState* PlayStorage(const EngineServices* s) {
    return static_cast<PlayStorageState*>(
        s->instance_storage(s->host, sizeof(PlayStorageState), alignof(PlayStorageState)));
}
bool PlayLoad(const EngineServices* s, bool) {
    if (!engine_supports_play(s)) return false;
    auto* st = PlayStorage(s);
    if (!st || st->magic != 0u || st->ticks != 0u) return false;
    st->magic = kPlayMagic;
    if (PlayStorage(s) != st) return false;
    const EngineDrawList act{{0, 0, 0, 1}, nullptr, 0u};
    return !s->draw_2d(s->host, &act);
}
void PlayTick(const EngineServices* s, f64) {
    if (auto* st = PlayStorage(s)) ++st->ticks;
}
void PlayUnload(const EngineServices* s, bool) {
    const EngineDrawList empty{{0, 0, 0, 1}, nullptr, 0u};
    CHECK_FALSE(s->draw_2d(s->host, &empty));
    REQUIRE((PlayStorage(s) != nullptr && PlayStorage(s)->magic == kPlayMagic));
}
const GameModuleApi* GetPlayModule() {
    static const GameModuleApi api{ENGINE_CONTRACT_ABI_VERSION,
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
                                   nullptr};
    return &api;
}

TEST_CASE("engine_contract: abi validation, static lifecycle, event bus, and play storage") {
    SimRuntime world;
    GameHost host{world};
    const EngineServices& svc = host.Services();
    CHECK((engine_validate_services_abi(&svc) && !engine_validate_services_abi(nullptr)));
    auto bad_s = svc;
    bad_s.abi_version = ENGINE_CONTRACT_ABI_VERSION + 1u;
    CHECK_FALSE(engine_validate_services_abi(&bad_s));
    auto tiny_s = svc;
    tiny_s.struct_size = 8u;
    CHECK_FALSE(engine_validate_services_abi(&tiny_s));

    auto empty_id = kValidStatic;
    empty_id.game_id = "";
    CHECK((engine_validate_game_module_abi(&kValidStatic) && !engine_validate_game_module_abi(nullptr) &&
           !engine_validate_game_module_abi(&kWrongAbi) && !engine_validate_game_module_abi(&kTruncSize) &&
           !engine_validate_game_module_abi(&empty_id)));
    CHECK_FALSE(
        (host.LoadStatic([] { return &kWrongAbi; }) || host.LoadStatic([] { return &kTruncSize; }) || host.IsLoaded()));

    std::vector<TelemetryPod> tels;
    std::vector<Str> loaded;
    std::vector<Str> unloading;
    auto st = world.EventsBus().Subscribe<PodBoundaryEvent>([&](const PodBoundaryEvent& ev) {
        if (ev.type_id == kTelemetryPodId && ev.payload.size() == sizeof(TelemetryPod)) {
            TelemetryPod p{};
            std::memcpy(&p, ev.payload.data(), sizeof(p));
            tels.push_back(p);
        }
    });
    auto sl = world.EventsBus().Subscribe<GameModuleLoadedEvent>([&](const auto& e) { loaded.push_back(e.game_id); });
    auto su =
        world.EventsBus().Subscribe<GameModuleUnloadingEvent>([&](const auto& e) { unloading.push_back(e.game_id); });

    g_static = {};
    REQUIRE(host.LoadStatic([] { return &kValidStatic; }));
    CHECK((host.IsLoaded() && host.IsModuleContract() && host.ActiveGameId() == "static.contract.test" &&
           g_static.loads == 1u && g_static.frame_ok && g_static.scene_ok && g_static.tlsf_ok && g_static.tel_ok &&
           g_static.pod_ok && loaded == std::vector<Str>{"static.contract.test"} && tels.empty()));

    host.Tick(1.0 / 60.0);
    host.RenderExtract(0.375);
    CHECK((g_static.ticks == 1u && g_static.render_extracts == 1u && g_static.last_alpha == doctest::Approx(0.375)));
    host.RenderExtract(2.5);
    CHECK(
        (g_static.last_alpha == doctest::Approx(1.0) && tels.size() == 1u && tels[0].tag == 7u && tels[0].delta == 42));

    u64 rgen = 0;
    Str rname;
    auto sr = world.EventsBus().Subscribe<SceneResetEvent>([&](const auto& e) {
        rgen = e.generation;
        rname = e.scene_name;
    });
    svc.scene_reset(svc.host, "castle_courtyard", true);
    CHECK((rgen == 1u && rname == "castle_courtyard" && world.Memory().Telemetry().scene_used == 0u));

    host.Unload();
    CHECK((g_static.quiesces == 1u && g_static.quiesced_before_unload && g_static.unloads == 1u &&
           unloading == std::vector<Str>{"static.contract.test"}));

    // Typed EventBus immediate/deferred/scoped/frame events + UAF-free dangling subscription.
    struct Listener {
        i32 sum = 0;
        void On(const TelemetryPod& e) { sum += e.delta; }
    } lis;
    ConnectionGroup grp;
    world.EventsBus().ConnectScoped<TelemetryPod, &Listener::On>(grp, lis);
    i32 lsum = 0;
    {
        auto s = world.EventsBus().Subscribe<TelemetryPod>([&](const auto& e) { lsum += e.delta * 2; });
        world.EventsBus().Trigger<TelemetryPod>(TelemetryPod{1u, 5});
        world.EventsBus().Emit<TelemetryPod>(TelemetryPod{2u, 10});
        CHECK((lis.sum == 5 && lsum == 10));
        world.EventsBus().Flush();
        CHECK((lis.sum == 15 && lsum == 30));
    }
    world.EventsBus().Trigger<TelemetryPod>(TelemetryPod{3u, 4});
    grp.DisconnectAll();
    world.EventsBus().Trigger<TelemetryPod>(TelemetryPod{4u, 99});
    CHECK((lis.sum == 19 && lsum == 30));

    u64 fb = 0;
    u64 fe = 0;
    auto sb = world.EventsBus().Subscribe<FrameBeginEvent>([&](const auto& e) { fb = e.frame_index; });
    auto se = world.EventsBus().Subscribe<FrameEndEvent>([&](const auto& e) { fe = e.frame_index; });
    world.BeginFrame(1.0 / 60.0);
    world.EndFrame();
    CHECK((fb == 1u && fe == 1u));
    EventSubscription dang;
    {
        EventBus lb;
        dang = lb.Subscribe<TelemetryPod>([](const auto&) {});
        CHECK(dang.Active());
    }
    CHECK_FALSE(dang.Active());

    // Prefix compatibility & tail probes.
    CHECK((engine_supports_play(&svc) && engine_supports_system_registration(&svc) && engine_supports_frame_hud(&svc) &&
           !engine_supports_play(nullptr) && !engine_supports_system_registration(nullptr) &&
           !engine_supports_frame_hud(nullptr)));
    auto min_p = svc;
    min_p.struct_size = static_cast<u32>(offsetof(EngineServices, instance_storage));
    CHECK((engine_validate_services_abi(&min_p) && !engine_supports_play(&min_p)));
    min_p.struct_size -= 1u;
    CHECK_FALSE(engine_validate_services_abi(&min_p));
    auto no_sys = svc;
    no_sys.struct_size = static_cast<u32>(offsetof(EngineServices, register_system));
    CHECK((engine_supports_play(&no_sys) && !engine_supports_system_registration(&no_sys) &&
           !engine_supports_frame_hud(&no_sys)));
    auto no_hud = svc;
    no_hud.struct_size = static_cast<u32>(offsetof(EngineServices, submit_hud));
    CHECK((engine_supports_system_registration(&no_hud) && !engine_supports_frame_hud(&no_hud)));
    for (u32 cap : {ENGINE_SERVICE_CAP_INSTANCE_STORAGE, ENGINE_SERVICE_CAP_INPUT, ENGINE_SERVICE_CAP_DRAW_2D}) {
        auto m = svc;
        m.capability_flags &= ~cap;
        CHECK_FALSE(engine_supports_play(&m));
    }
    auto p1 = svc;
    p1.instance_storage = nullptr;
    CHECK_FALSE(engine_supports_play(&p1));
    auto p2 = svc;
    p2.read_input = nullptr;
    CHECK_FALSE(engine_supports_play(&p2));
    auto p3 = svc;
    p3.draw_2d = nullptr;
    CHECK_FALSE(engine_supports_play(&p3));

    // Isolated per-host play storage & lifetime.
    SimRuntime wa;
    SimRuntime wb;
    GameHost ha{wa};
    GameHost hb{wb};
    CHECK(ha.Services().instance_storage(ha.Services().host, sizeof(PlayStorageState), alignof(PlayStorageState)) ==
          nullptr);
    REQUIRE((ha.LoadStatic(&GetPlayModule) && hb.LoadStatic(&GetPlayModule)));
    auto* sa = PlayStorage(&ha.Services());
    auto* sb_p = PlayStorage(&hb.Services());
    REQUIRE((sa && sb_p && sa != sb_p && sa->magic == kPlayMagic));
    CHECK((ha.Services().instance_storage(ha.Services().host, 0u, alignof(PlayStorageState)) == nullptr &&
           ha.Services().instance_storage(ha.Services().host, sizeof(PlayStorageState), 3u) == nullptr &&
           ha.Services().instance_storage(ha.Services().host, sizeof(PlayStorageState) + 8u,
                                          alignof(PlayStorageState)) == nullptr));
    ha.Tick(1.0 / 60.0);
    ha.Tick(1.0 / 60.0);
    hb.Tick(1.0 / 60.0);
    CHECK((sa->ticks == 2u && sb_p->ticks == 1u));
    ha.Unload();
    CHECK((!ha.IsLoaded() && PlayStorage(&ha.Services()) == nullptr && hb.IsLoaded()));
    hb.Tick(1.0 / 60.0);
    REQUIRE(ha.LoadStatic(&GetPlayModule));
    CHECK((PlayStorage(&ha.Services())->ticks == 0u && sb_p->ticks == 2u));
    ha.Unload();
    hb.Unload();
}

TEST_CASE("engine_contract: luau hot-reload rollback and max_script_bytes enforcement") {
    SimRuntime world;
    LuauHost luau{world, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};
    auto& pipe = world.Rules().GetOrCreate<LuauRuleContext>("combat_dmg"_id);
    pipe.AddRule("base"_id, RuleStage::Resolve, 10, [](LuauRuleContext& c, bool&) { c.value *= 2.0; });
    std::vector<ScriptReloadedEvent> evs;
    auto sub = world.EventsBus().Subscribe<ScriptReloadedEvent>([&](const auto& e) { evs.push_back(e); });

    ModScriptSet mod{};
    mod.mod_id = "battle_mod";
    mod.control_luau = R"luau(
        saves.set("phase", "v1_active"); saves.set("ticks", "0")
        systems.register("Sim", "bm_tick", function() saves.set("ticks", tostring((tonumber(saves.get("ticks")) or 0) + 1)) end, 5)
        rules.add("combat_dmg", "mod_add", "before", 1, function(v, c) return v + 15, c end)
        events.subscribe("battle_ping", function(p) saves.set("last_ping", "v1:" .. tostring(p)) end)
        ui.action { id = "status", label = "S", on_press = function() return "v1_ok" end }
    )luau";
    REQUIRE(luau.RunStage2Control(std::array{mod}).has_value());
    world.Events().Enqueue(LuauNamedEvent{"battle_ping"_id, 7.0});
    world.Tick(1.0 / 60.0);
    LuauRuleContext c{100.0, "hit", {}};
    REQUIRE((pipe.Execute(c) && c.value == doctest::Approx(230.0) &&
             luau.ActivateOption("battle_mod", "status").value_or("") == "v1_ok"));

    // Syntax error, runtime error, and quota-exceeded reload all roll back cleanly.
    CHECK_FALSE(luau.ReloadMod("battle_mod", "function broken( return end").has_value());
    CHECK_FALSE(luau.ReloadMod("battle_mod", R"luau(
        saves.set("phase", "BAD"); rules.add("combat_dmg", "mod_add", "before", 1, function(v, c) return v + 9999, c end)
        error("simulated runtime crash")
    )luau")
                    .has_value());
    world.Events().Enqueue(LuauNamedEvent{"battle_ping"_id, 9.0});
    world.Tick(1.0 / 60.0);
    auto q_err = luau.ReloadMod("battle_mod", "saves.set('phase','INF'); while true do end");
    CHECK((!q_err.has_value() && q_err.error().message.contains("quota") && luau.ReloadGeneration("battle_mod") == 0u &&
           evs.size() == 3u && !evs.back().succeeded));

    // VFS reload respects mount priority & verifies rollback preserved v1 saves/ticks/events.
    constexpr StrView kPath = "mods/battle_mod/scripts/control.luau";
    const Str v2 = R"luau(
        assert(saves.get("phase") == "v1_active" and saves.get("ticks") == "2" and saves.get("last_ping") == "v1:9")
        saves.set("phase", "v2_active")
        rules.add("combat_dmg", "mod_add", "before", 1, function(v, c) return v + 40, c end)
        ui.action { id = "status", label = "S", on_press = function() return "v2_ok" end }
    )luau";
    io::Vfs files;
    files.Add(*io::MakeMemoryMount({{Str(kPath), fixtures::ToBytes("error('low prio')")}}), 10);
    files.Add(*io::MakeMemoryMount({{Str(kPath), fixtures::ToBytes(v2)}}), 20);
    CHECK(luau.ReloadModFromFile("battle_mod", files, "mods/missing.luau").error().message.contains("not found"));
    CHECK(luau.ReloadModFromFile("battle_mod", files, "mods/battle_mod/scripts").error().message.contains("not found"));
    REQUIRE(luau.ReloadModFromFile("battle_mod", files, kPath).has_value());
    CHECK((luau.ReloadGeneration("battle_mod") == 1u && evs.back().succeeded &&
           luau.ActivateOption("battle_mod", "status").value_or("") == "v2_ok"));
    LuauRuleContext c2{100.0, "hit", {}};
    REQUIRE((pipe.Execute(c2) && c2.value == doctest::Approx(280.0)));

    // max_script_bytes covers Eval, Stage 1 (all 3 phases), Stage 2, ReloadMod, and ReloadModFromFile.
    constexpr usize kLim = 96;
    auto pad = [](StrView b) {
        Str s(b);
        if (s.size() < kLim) s.append(kLim - s.size(), ' ');
        return s;
    };
    SimRuntime lw;
    LuauHost lim{lw, LuauQuotas{usize{16} * 1024 * 1024, 50'000, kLim}};
    CHECK(lim.EvalModChunk("m", "ok", pad("local a = 1")).has_value());
    CHECK(lim.EvalModChunk("m", "big", pad("local a = 1") + " ").error().message.contains("too large"));
    files.Add(*io::MakeMemoryMount({{"mods/big.luau", fixtures::ToBytes(Str(kLim + 1, 'x'))}}));
    CHECK(lim.ReloadModFromFile("m", files, "mods/big.luau").error().message.contains("too large"));

    ModScriptSet dm{};
    dm.mod_id = "d";
    dm.data_luau = pad("data.extend({{type='item',id='q'}})");
    dm.data_updates_luau = pad("data.patch('item','q',{power=2})");
    dm.data_final_fixes_luau = pad("data.patch('item','q',{ok=true})");
    REQUIRE(lim.RunStage1Data(std::array{dm}).has_value());
    CHECK(lim.Prototypes().find("item", "q")->numbers.at("power") == doctest::Approx(2.0));
    const Str over_d = pad("data.extend({{type='item',id='o'}})") + " ";
    for (int ph = 0; ph < 3; ++ph) {
        ModScriptSet o{};
        o.mod_id = "o";
        if (ph == 0) {
            o.data_luau = over_d;
        } else if (ph == 1) {
            o.data_updates_luau = over_d;
        } else {
            o.data_final_fixes_luau = over_d;
        }
        CHECK(lim.RunStage1Data(std::array{o}).error().message.contains("too large"));
    }
    auto& qp = lw.Rules().GetOrCreate<LuauRuleContext>("qp"_id);
    ModScriptSet cm{};
    cm.mod_id = "c";
    cm.control_luau = pad("rules.add('qp','r','before',1,function(v) return v+7 end)");
    REQUIRE(lim.RunStage2Control(std::array{cm}).has_value());
    cm.control_luau = pad("saves.set('a','b')") + " ";
    CHECK(lim.RunStage2Control(std::array{cm}).error().message.contains("too large"));
    REQUIRE(lim.ReloadMod("c", pad("rules.add('qp','r','before',1,function(v) return v+9 end)")).has_value());
    CHECK(lim.ReloadMod("c", pad("error(") + " ").error().message.contains("too large"));
    LuauRuleContext qc{100.0, "h", {}};
    REQUIRE((qp.Execute(qc) && qc.value == doctest::Approx(109.0)));
}

TEST_CASE("engine_contract: play_input, draw_2d validation, subtables, v1.1 extensions, caches, and exec_dev_command") {
    SimRuntime world;
    GameHost host{world};
    auto& br = world.Bridge();
    br.width = 1280u;
    br.height = 720u;
    br.input.held_mask = ENGINE_INPUT_UP | ENGINE_INPUT_CONFIRM | ENGINE_INPUT_MENU;
    br.input.pressed_mask = ENGINE_INPUT_CONFIRM;
    br.input.move_x = 0.5f;
    br.input.move_y = -0.25f;
    br.vfs_provider.stat_file = [](void*, cstr p, u64* sz, bool* d, bool* ex) {
        const bool f = StrView{p} == "areas/test.bin";
        if (ex) *ex = f;
        if (sz) *sz = f ? 4u : 0u;
        if (d) *d = false;
        return true;
    };
    br.vfs_provider.read_file = [](void*, cstr p, u8* out, usize cap, usize* sz) {
        if (StrView{p} != "areas/test.bin" || !sz) return false;
        *sz = 4u;
        if (cap < 4u || !out) return false;
        out[0] = 1;
        out[1] = 2;
        out[2] = 3;
        out[3] = 4;
        return true;
    };

    const EngineServices& svc = host.Services();
    CHECK((engine_supports_render(&svc) && engine_supports_audio(&svc) && engine_supports_vfs(&svc) &&
           engine_supports_ui(&svc)));
    auto leg = svc;
    leg.struct_size = static_cast<u32>(offsetof(EngineServices, render));
    CHECK((engine_validate_services_abi(&leg) && !engine_supports_render(&leg) && !engine_supports_audio(&leg) &&
           !engine_supports_vfs(&leg) && !engine_supports_ui(&leg)));
    auto no_r = svc;
    no_r.capability_flags &= ~ENGINE_SERVICE_CAP_RENDER;
    CHECK((!engine_supports_render(&no_r) && engine_supports_audio(&no_r)));
    auto no_u = svc;
    no_u.ui = nullptr;
    CHECK_FALSE(engine_supports_ui(&no_u));

    EngineQuad quads[2] = {{0.1f, 0.2f, 0.3f, 0.4f, {1, 0.5f, 0.25f, 1}, 3u}, {0.5f, 0.6f, 0, 0.1f, {0, 0, 0, 0}, 7u}};
    EngineDrawList list{{0.125f, 0.25f, 0.5f, 1}, quads, 2u};
    CHECK_FALSE(svc.draw_2d(svc.host, &list));
    REQUIRE(host.LoadStatic(&GetPlayModule));

    EngineGameInput in{};
    REQUIRE((svc.read_input(svc.host, &in) && !svc.read_input(svc.host, nullptr)));
    CHECK((in.held_mask == br.input.held_mask && in.width == 1280u && in.move_x == doctest::Approx(0.5f)));
    REQUIRE(svc.draw_2d(svc.host, &list));
    quads[0].x = 0.9f;
    CHECK((br.frame.quads.size() == 2u && br.frame.quads[0].x == doctest::Approx(0.1f)));

    // Invalid draws (NaN, negative size, alpha > 1, null/oversized, headless, over-capacity) leave output untouched.
    const float nan = std::nanf("");
    auto bc = list;
    bc.clear_color.r = nan;
    CHECK_FALSE(svc.draw_2d(svc.host, &bc));
    for (EngineQuad bq : std::array{EngineQuad{nan, 0, 1, 1, {1, 1, 1, 1}, 0}, EngineQuad{0, 0, -1, 1, {1, 1, 1, 1}, 0},
                                    EngineQuad{0, 0, 1, 1, {1, 1, 1, 1.5f}, 0}}) {
        EngineDrawList bl{list.clear_color, &bq, 1u};
        CHECK_FALSE(svc.draw_2d(svc.host, &bl));
    }
    EngineDrawList nq{list.clear_color, nullptr, 1u};
    EngineDrawList ov{list.clear_color, quads, ~usize{0}};
    CHECK_FALSE((svc.draw_2d(svc.host, &nq) || svc.draw_2d(svc.host, &ov) || svc.draw_2d(svc.host, nullptr)));
    br.width = 0u;
    br.height = 0u;
    CHECK_FALSE(svc.draw_2d(svc.host, &list));
    br.width = 1280u;
    br.height = 720u;
    br.quad_capacity = 1u;
    CHECK_FALSE(svc.draw_2d(svc.host, &list));
    CHECK(br.frame.quads.size() == 2u);

    // Render, Audio, VFS, UI subtables + v1.1 extensions (R8_INDEXED, overbright [0..16], retained mesh, backdrop,
    // video, input).
    const EngineCamera cam{{1, 2, 3}, {0.5f, 0, 0.7f}, {0, 0, 0, 1}, 14, 1.6f, 0.1f, 300, 2u, true};
    auto bad_cam = cam;
    bad_cam.far_plane = 0.05f;
    REQUIRE((svc.render->set_camera(svc.host, &cam) && !svc.render->set_camera(svc.host, &bad_cam)));
    u8 px[16]{255, 0, 0, 255};
    const EngineTexture t1{77u, 2u, 2u, px, 16u, true};
    REQUIRE(svc.render->upload_texture(svc.host, &t1));
    px[0] = 0u;
    CHECK(std::to_integer<u8>(br.frame.textures[0].rgba8[0]) == 255u);
    const EngineSprite sp{{0, 1, 2}, {1.5f, 2},          {0.5f, 1}, {0, 0}, {1, 1}, {1, 1, 1, 1}, 77u,  0u,
                          2u,        ENGINE_BLEND_ALPHA, true,      false,  true,   false,        false};
    REQUIRE((svc.render->draw_sprites(svc.host, &sp, 1u) && br.frame.world_sprites.size() == 1u));

    const i16 pcm[4]{100, -100, 200, -200};
    REQUIRE((svc.audio->play_music(svc.host, 5u, 0.8f, true) && svc.audio->submit_pcm(svc.host, pcm, 2u, 48000u)));
    CHECK((br.frame.audio_commands.size() == 1u && br.frame.pcm_buffer.size() == 4u &&
           br.frame.pcm_sample_rate == 48000u));

    EngineFileInfo fi{};
    u8 buf[4]{};
    usize got = 0u;
    REQUIRE((svc.vfs->stat_file(svc.host, "areas/test.bin", &fi) && fi.exists && fi.size == 4u &&
             svc.vfs->read_file(svc.host, "areas/test.bin", buf, 4u, &got) && got == 4u && buf[3] == 4u));

    EngineUIValue uv{};
    uv.kind = ENGINE_UI_INT;
    uv.integer = 42;
    const EngineRumble rmb{0.5f, 0.25f, 120u};
    REQUIRE((svc.ui->show_screen(svc.host, "hud") && svc.ui->set_value(svc.host, "party.hp", &uv) &&
             svc.ui->notify(svc.host, 1u, "Saved", "Slot 1", 2.0f) && svc.ui->rumble(svc.host, &rmb)));
    CHECK((br.frame.ui_commands.show_screens.size() == 1u && br.frame.rumble.duration_ms == 120u));

    // v1.1 Render/Audio/Video/Input + overflow/pitch guards.
    const contract::HostServices v11{&svc};
    EngineRender v10r = *svc.render;
    v10r.struct_size = static_cast<u32>(offsetof(EngineRender, create_mesh));
    EngineAudio v10a = *svc.audio;
    v10a.struct_size = static_cast<u32>(offsetof(EngineAudio, set_voice_params));
    auto v10s = svc;
    v10s.render = &v10r;
    v10s.audio = &v10a;
    const contract::HostServices v10{&v10s};
    CHECK((v10.Render().CreateMesh(EngineMesh{}) == 0u && !v10.Render().CaptureBackdrop(1u) &&
           !v10.Audio().SetVoiceParams(1u, 1, 1, 0) && !v10.Audio().AttachSynth("t", nullptr, nullptr)));

    const std::array<u8, 64> dummy{};
    EngineTexture idx_t{900u, 5u, 2u, dummy.data(), 16u, true};
    idx_t.format = ENGINE_TEXTURE_FORMAT_R8_INDEXED;
    idx_t.row_pitch_align = 4u;
    REQUIRE(v11.Render().UploadTexture(idx_t));
    // 64-bit mul overflow & pitch cap rejections.
    for (auto [w, h, fmt, align] :
         std::array{std::tuple{0x80000000u, 0x80000000u, ENGINE_TEXTURE_FORMAT_RGBA8, u16{1u}},
                    std::tuple{0x80000001u, 0x80000000u, ENGINE_TEXTURE_FORMAT_RGBA8, u16{1u}},
                    std::tuple{0x10000001u, 1u, ENGINE_TEXTURE_FORMAT_R8_INDEXED, u16{256u}}}) {
        EngineTexture bt{1001u, w, h, dummy.data(), 0u, true};
        bt.format = fmt;
        bt.row_pitch_align = align;
        CHECK_FALSE(v11.Render().UploadTexture(bt));
    }

    const EngineVertex mv[3] = {{{0, 0, 0}, {0, 0}, {2, 4, 16, 1}, {0, 1, 0}},
                                {{1, 0, 0}, {1, 0}, {1.5f, 1.5f, 1.5f, 1}, {0, 1, 0}},
                                {{0, 1, 0}, {0, 1}, {0.5f, 0.5f, 0.5f, 1}, {0, 1, 0}}};
    const u32 mi[3]{0, 1, 2};
    EngineMesh m{};
    m.vertices = mv;
    m.vertex_count = 3u;
    m.indices = mi;
    m.index_count = 3u;
    m.texture_id = 900u;
    m.palette_id = 42u;
    m.palette_row = 3u;
    m.abr_mode = 1u;
    m.semi_transparent = true;
    m.scissor = {10, 20, 300, 200, true};
    REQUIRE(v11.Render().DrawMeshes(&m, 1u));
    EngineVertex tb = mv[0];
    tb.color.r = 16.5f;
    EngineMesh bm = m;
    bm.vertices = &tb;
    bm.vertex_count = 1u;
    bm.indices = nullptr;
    bm.index_count = 0u;
    CHECK_FALSE(v11.Render().DrawMeshes(&bm, 1u));

    br.track_retired_meshes = true;
    const u64 mh = v11.Render().CreateMesh(m);
    REQUIRE(mh != 0u);
    EngineRetainedMeshDraw rd{};
    rd.mesh_handle = mh;
    rd.transform[0] = rd.transform[5] = rd.transform[10] = rd.transform[15] = 1;
    REQUIRE((v11.Render().DrawRetainedMeshes(&rd, 1u) && v11.Render().CaptureBackdrop(777u)));
    v11.Render().DestroyMesh(mh);
    CHECK((br.retained_meshes.empty() && br.retired_mesh_ids == std::vector<u64>{mh}));

    const EngineVec3 vp{1, 2, 3};
    REQUIRE((v11.Audio().SetVoiceParams(11u, 0.75f, 1.25f, -0.5f, &vp, true) &&
             v11.Audio().AttachSynth("spu", +[](void*, f32*, u32, u32, u32) {}, nullptr)));
    br.video_provider.open = [](void*, contract::StrView p) -> u64 {
        return StrView{p.utf8, p.size} == "movies/intro.webm" ? 55u : 0u;
    };
    br.video_provider.read_frame = [](void*, u64 h, contract::VideoFrame* o) {
        if (h != 55u || !o) return false;
        o->width = 320u;
        return true;
    };
    br.video_provider.close = [](void*, u64) {};
    EngineVideoFrame vf{};
    REQUIRE((v11.Video().Available() && v11.Video().Open({"movies/intro.webm", 17u}) == 55u &&
             v11.Video().ReadFrame(55u, &vf) && vf.width == 320u));
    v11.Video().Close(55u);

    br.input.look_x = 0.25f;
    br.input.trigger_l = 0.8f;
    br.input.released_mask = ENGINE_INPUT_CANCEL;
    br.input.actions.push_back({("dash"_id).hash, 1.0f, true, true, false, false});
    EngineGameInput in11{};
    REQUIRE((v11.Presentation().ReadInput(&in11) && in11.look_x == doctest::Approx(0.25f) && in11.action_count == 1u &&
             in11.actions[0].action_id == ("dash"_id).hash));

    host.Unload();

    // Bounded texture/palette LRU eviction & dedup.
    {
        SimRuntime cw;
        GameHost ch{cw};
        auto& cbr = cw.Bridge();
        cbr.texture_cache.max_entries = 4u;
        cbr.texture_cache.max_bytes = 64u;
        cbr.palette_cache.max_entries = 3u;
        REQUIRE(ch.LoadStatic(&GetPlayModule));
        const contract::HostServices csvc{&ch.Services()};
        const std::array<u8, 16> pa{1, 2, 3, 255};
        const std::array<u8, 16> pb{9, 8, 7, 255};
        auto up = [&](u64 id, const std::array<u8, 16>& p) {
            return csvc.Render().UploadTexture({id, 2u, 2u, p.data(), 16u, true});
        };
        REQUIRE((up(1, pa) && up(2, pa) && up(3, pa) && up(4, pa)));
        EngineSprite sp1 = sp;
        sp1.texture_id = 1u;
        REQUIRE((csvc.Render().DrawSprites(&sp1, 1u) && up(5, pb)));
        CHECK((cbr.texture_cache.by_id.contains(1u) && !cbr.texture_cache.by_id.contains(2u) &&
               cbr.texture_cache.by_id.contains(5u)));
        REQUIRE(up(2, pb));
        const u64 rev2 = cbr.frame.textures[cbr.texture_cache.by_id.at(2u)].revision;
        REQUIRE(up(2, pb));
        CHECK(cbr.frame.textures[cbr.texture_cache.by_id.at(2u)].revision == rev2);
        std::array<u8, 36> big{};
        big.fill(7u);
        REQUIRE(csvc.Render().UploadTexture({2u, 3u, 3u, big.data(), 36u, true}));
        CHECK((cbr.frame.textures[cbr.texture_cache.by_id.at(2u)].revision == rev2 + 1u &&
               cbr.texture_cache.bytes_used <= 64u));
        const std::array<u32, 2> pal{0xffffffffu, 0xff0000ffu};
        for (u64 pid : {10u, 20u, 30u, 40u}) REQUIRE(csvc.Render().SetPalette(pid, pal.data(), 2u));
        CHECK((cbr.frame.palettes.size() == 3u && !cbr.palette_cache.by_id.contains(10u) &&
               cbr.palette_cache.by_id.contains(40u)));
        ch.Unload();
    }

    // v1.0 compat module vs v1.1 module callbacks + single-invocation exec_dev_command on oversized reply.
    static u32 g_cmd_calls = 0u;
    static const GameModuleApi v10_mod = [] {
        GameModuleApi a{};
        a.abi_version = ENGINE_CONTRACT_ABI_VERSION;
        a.struct_size = static_cast<u32>(offsetof(GameModuleApi, reload_mods));
        a.state_schema_version = 1u;
        a.game_id = "v10";
        a.game_version = "1.0.0";
        a.on_load = &PlayLoad;
        a.on_unload = &PlayUnload;
        a.on_tick = &PlayTick;
        return a;
    }();
    static const GameModuleApi v11_mod = [] {
        GameModuleApi a = v10_mod;
        a.struct_size = static_cast<u32>(sizeof(GameModuleApi));
        a.game_id = "v11";
        a.reload_mods = [](const EngineServices*, const EngineStrView* p, usize n) {
            return n == 1u && StrView{p[0].utf8, p[0].size} == "mods/a.zip";
        };
        a.query_domain_json = [](const EngineServices*, EngineStrView d, char* o, usize cap, usize* sz) {
            if (!sz || StrView{d.utf8, d.size} != "party") return false;
            constexpr StrView kPartyJson = "{\"hp\":100}";
            *sz = kPartyJson.size();
            if (cap >= kPartyJson.size() && o) std::memcpy(o, kPartyJson.data(), kPartyJson.size());
            return true;
        };
        a.exec_dev_command = [](const EngineServices*, EngineStrView c, char* o, usize cap, usize* sz) {
            if (!sz) return false;
            ++g_cmd_calls;
            const StrView t{c.utf8, c.size};
            usize len = 0u;
            if (t == "inc_8k") {
                len = 8192u;
            } else if (t == "inc_huge") {
                len = 131072u;
            }
            if (len == 0u) return false;
            *sz = len;
            if (cap >= len && o) std::memset(o, 'A', len);
            return true;
        };
        return a;
    }();
    CHECK((engine_validate_game_module_abi(&v10_mod) && !engine_module_supports_reload_mods(&v10_mod)));
    REQUIRE(host.LoadStatic([] { return &v10_mod; }));
    Str reply;
    CHECK_FALSE((host.ReloadMods({}) || host.QueryDomainJson("party", reply) || host.ExecDevCommand("inc_8k", reply)));
    host.Unload();

    g_cmd_calls = 0u;
    REQUIRE(host.LoadStatic([] { return &v11_mod; }));
    const std::array<StrView, 1> ml{"mods/a.zip"};
    REQUIRE((host.ReloadMods(ml) && host.QueryDomainJson("party", reply) && reply == "{\"hp\":100}"));
    REQUIRE((host.ExecDevCommand("inc_8k", reply) && reply.size() == 8192u && g_cmd_calls == 1u));
    CHECK((!host.ExecDevCommand("inc_huge", reply) && reply.empty() && g_cmd_calls == 2u));
    host.Unload();
}

TEST_CASE("engine_contract: submit_draw_meta validation, frame clear, and backward compatibility") {
    SimRuntime world;
    GameHost host{world};
    auto& br = world.Bridge();
    const EngineServices& svc = host.Services();
    const contract::HostServices hs{&svc};

    CHECK((engine_supports_draw_meta(&svc) && contract::SupportsDrawMeta(&svc) && hs.Render().SupportsDrawMeta()));

    EngineDrawMeta items[2]{};
    items[0].struct_size = static_cast<u32>(sizeof(EngineDrawMeta));
    items[0].draw_id = 101u;
    items[0].render_class = static_cast<u8>(contract::RenderClass::Terrain);
    items[0].flags = contract::kDrawMetaFlagGrounded | contract::kDrawMetaFlagOccluder;
    items[0].support_y = 0.0f;
    items[0].normal_tex_id = 1001u;
    items[0].orm_tex_id = 1002u;
    items[0].emissive_tex_id = 0u;

    items[1].struct_size = static_cast<u32>(sizeof(EngineDrawMeta));
    items[1].draw_id = 202u;
    items[1].render_class = static_cast<u8>(contract::RenderClass::Actor);
    items[1].flags = contract::kDrawMetaFlagNoBloom;
    items[1].support_y = 1.75f;
    items[1].normal_tex_id = 2001u;
    items[1].orm_tex_id = 2002u;
    items[1].emissive_tex_id = 2003u;

    // Inactive host rejects submit_draw_meta before module load.
    CHECK_FALSE(hs.Render().SubmitDrawMeta(items, 2u));
    CHECK(br.frame.draw_meta.empty());

    REQUIRE(host.LoadStatic(&GetPlayModule));

    // Valid submit copies by value (zero retained pointers).
    REQUIRE(hs.Render().SubmitDrawMeta(items, 2u));
    items[0].draw_id = 9999u;
    items[0].support_y = -99.0f;
    REQUIRE(br.frame.draw_meta.size() == 2u);
    CHECK((br.frame.draw_meta[0].draw_id == 101u &&
           br.frame.draw_meta[0].render_class == static_cast<u8>(contract::RenderClass::Terrain) &&
           br.frame.draw_meta[0].flags == (contract::kDrawMetaFlagGrounded | contract::kDrawMetaFlagOccluder) &&
           br.frame.draw_meta[0].support_y == doctest::Approx(0.0f) && br.frame.draw_meta[0].normal_tex_id == 1001u &&
           br.frame.draw_meta[0].orm_tex_id == 1002u));
    CHECK((br.frame.draw_meta[1].draw_id == 202u &&
           br.frame.draw_meta[1].render_class == static_cast<u8>(contract::RenderClass::Actor) &&
           br.frame.draw_meta[1].flags == contract::kDrawMetaFlagNoBloom &&
           br.frame.draw_meta[1].support_y == doctest::Approx(1.75f) &&
           br.frame.draw_meta[1].emissive_tex_id == 2003u));

    // Restore valid items[0] and verify invalid submissions reject cleanly without mutating draw_meta.
    items[0].draw_id = 101u;
    items[0].support_y = 0.0f;

    EngineDrawMeta short_size = items[0];
    short_size.struct_size = static_cast<u32>(sizeof(EngineDrawMeta) - 1u);
    CHECK_FALSE(hs.Render().SubmitDrawMeta(&short_size, 1u));
    short_size.struct_size = 0u;
    CHECK_FALSE(hs.Render().SubmitDrawMeta(&short_size, 1u));

    EngineDrawMeta nan_y = items[0];
    nan_y.support_y = std::nanf("");
    CHECK_FALSE(hs.Render().SubmitDrawMeta(&nan_y, 1u));

    EngineDrawMeta pos_inf_y = items[0];
    pos_inf_y.support_y = std::numeric_limits<f32>::infinity();
    CHECK_FALSE(hs.Render().SubmitDrawMeta(&pos_inf_y, 1u));

    EngineDrawMeta neg_inf_y = items[0];
    neg_inf_y.support_y = -std::numeric_limits<f32>::infinity();
    CHECK_FALSE(hs.Render().SubmitDrawMeta(&neg_inf_y, 1u));

    EngineDrawMeta bad_class = items[0];
    bad_class.render_class = static_cast<u8>(ENGINE_RENDER_CLASS_UI + 1u);
    CHECK_FALSE(hs.Render().SubmitDrawMeta(&bad_class, 1u));
    bad_class.render_class = 255u;
    CHECK_FALSE(hs.Render().SubmitDrawMeta(&bad_class, 1u));

    // Second item invalid after valid first item must not partially mutate draw_meta.
    EngineDrawMeta mixed[2] = {items[0], bad_class};
    CHECK_FALSE(hs.Render().SubmitDrawMeta(mixed, 2u));

    // Null pointer with count > 0 fails cleanly.
    CHECK_FALSE(hs.Render().SubmitDrawMeta(nullptr, 1u));

    // Previous valid draw_meta must remain intact after all rejected calls.
    REQUIRE(br.frame.draw_meta.size() == 2u);
    CHECK((br.frame.draw_meta[0].draw_id == 101u && br.frame.draw_meta[1].draw_id == 202u));

    // Clearing on next frame (count == 0 with null pointer) succeeds and empties draw_meta.
    REQUIRE(hs.Render().SubmitDrawMeta(nullptr, 0u));
    CHECK(br.frame.draw_meta.empty());

    // Backward compatibility: older EngineRender with smaller struct_size or null submit_draw_meta.
    EngineRender old_render = *svc.render;
    old_render.struct_size = static_cast<u32>(offsetof(EngineRender, submit_draw_meta));
    EngineServices old_svc = svc;
    old_svc.render = &old_render;
    const contract::HostServices old_hs{&old_svc};
    CHECK((contract::SupportsRender(&old_svc) && !contract::SupportsDrawMeta(&old_svc) &&
           !old_hs.Render().SupportsDrawMeta() && !old_hs.Render().SubmitDrawMeta(items, 2u)));

    // Existing render calls continue working unchanged on older EngineRender.
    const EngineSprite sp{{0, 1, 2}, {1.0f, 1.0f},       {0.5f, 1.0f}, {0, 0}, {1, 1}, {1, 1, 1, 1}, 0u,   0u,
                          2u,        ENGINE_BLEND_ALPHA, true,         false,  true,   false,        false};
    REQUIRE((old_hs.Render().DrawSprites(&sp, 1u) && br.frame.world_sprites.size() == 1u));

    EngineRender null_cb_render = *svc.render;
    null_cb_render.submit_draw_meta = nullptr;
    EngineServices null_cb_svc = svc;
    null_cb_svc.render = &null_cb_render;
    const contract::HostServices null_cb_hs{&null_cb_svc};
    CHECK((contract::SupportsRender(&null_cb_svc) && !contract::SupportsDrawMeta(&null_cb_svc) &&
           !null_cb_hs.Render().SupportsDrawMeta() && !null_cb_hs.Render().SubmitDrawMeta(items, 2u)));

    host.Unload();
}

TEST_CASE("engine_contract: v1.4 active_locale and EngineUI::draw_text box-aware UTF-8/CJK rendering") {
    SimRuntime world;
    auto& br = world.Bridge();
    br.active_locale = "ja-JP";
    GameHost host{world};
    REQUIRE(host.LoadStatic([] { return &kValidStatic; }));

    const EngineServices& svc = host.Services();
    const contract::HostServices hs{&svc};
    CHECK((contract::SupportsUiDrawText(&svc) && hs.UI().SupportsDrawText()));
    REQUIRE(contract::ActiveLocale(&svc) != nullptr);
    CHECK(StrView{contract::ActiveLocale(&svc)} == "ja-JP");
    CHECK(StrView{hs.Runtime().ActiveLocale()} == "ja-JP");

    host.SetActiveLocale("pt-BR");
    REQUIRE(contract::ActiveLocale(&svc) != nullptr);
    CHECK(StrView{contract::ActiveLocale(&svc)} == "pt-BR");

    // Virtual 320x240 text draw with CJK + wrapping survives draw_2d and submit_hud.
    const Str utf8_msg = "こんにちは世界 Hello World";
    EngineUiTextDraw desc{};
    desc.struct_size = static_cast<u32>(sizeof(EngineUiTextDraw));
    desc.flags = ENGINE_UI_TEXT_FLAG_SHADOW | ENGINE_UI_TEXT_FLAG_BOLD | ENGINE_UI_TEXT_FLAG_MONOSPACE |
                 ENGINE_UI_TEXT_FLAG_WRAP | ENGINE_UI_TEXT_FLAG_CLIP;
    desc.utf8 = utf8_msg.c_str();
    desc.utf8_size = utf8_msg.size();
    desc.x = 24.0f;
    desc.y = 160.0f;
    desc.box_width = 96.0f;
    desc.box_height = 48.0f;
    desc.font_scale = 1.0f;
    desc.line_height = 14.0f;
    desc.viewport_w = 320u;
    desc.viewport_h = 240u;
    desc.color = EngineColor{1.0f, 1.0f, 1.0f, 1.0f};
    desc.shadow_color = EngineColor{0.1f, 0.2f, 0.3f, 0.85f};
    desc.clip = EngineScissorRect{0, 0, 320, 240, true};
    desc.layer = 920u;
    REQUIRE(hs.UI().DrawText(desc));
    CHECK(br.frame.ui_commands.text_draws.size() >= 2u);
    CHECK(br.frame.labels.size() == br.frame.ui_commands.text_draws.size());
    const auto& first_lbl = br.frame.ui_commands.text_draws.front();
    CHECK((first_lbl.has_explicit_shadow && first_lbl.shadow_enabled && first_lbl.bold && first_lbl.monospace &&
           first_lbl.shadow_rgba.x == doctest::Approx(0.1f) && first_lbl.shadow_rgba.y == doctest::Approx(0.2f) &&
           first_lbl.shadow_rgba.z == doctest::Approx(0.3f) && first_lbl.shadow_rgba.w == doctest::Approx(0.85f)));

    const EngineDrawList dl{{0, 0, 0, 1}, nullptr, 0u};
    REQUIRE(hs.Presentation().Draw2D(&dl));
    CHECK(br.frame.labels.size() == br.frame.ui_commands.text_draws.size());

    const EngineFrameHud hud{};
    REQUIRE(hs.Presentation().SubmitHUD(&hud));
    CHECK(br.frame.labels.size() == br.frame.ui_commands.text_draws.size());

    // Invalid struct_size or NaN rejects cleanly.
    EngineUiTextDraw bad = desc;
    bad.struct_size = sizeof(EngineUiTextDraw) - 1u;
    CHECK_FALSE(hs.UI().DrawText(bad));
    bad = desc;
    bad.x = std::nanf("");
    CHECK_FALSE(hs.UI().DrawText(bad));

    // Backward compatibility: older EngineServices / EngineUI without v1.4 tail.
    EngineServices old_svc = svc;
    old_svc.struct_size = static_cast<u32>(offsetof(EngineServices, active_locale));
    CHECK(contract::ActiveLocale(&old_svc) == nullptr);
    EngineUI old_ui = *svc.ui;
    old_ui.struct_size = static_cast<u32>(offsetof(EngineUI, draw_text));
    old_svc.ui = &old_ui;
    CHECK_FALSE(contract::SupportsUiDrawText(&old_svc));

    // Next Tick clears prior tick's text_draws.
    host.Tick(1.0 / 60.0);
    CHECK(br.frame.ui_commands.text_draws.empty());
    host.Unload();

    // Decoupled present: repeated RenderExtract() calls between ticks must preserve on_tick text_draws
    // while clearing prior on_render_extract text_draws so labels never accumulate.
    static const auto kDecoupledTick = [](const EngineServices* s, double) {
        EngineUiTextDraw td{};
        td.struct_size = static_cast<u32>(sizeof(EngineUiTextDraw));
        td.utf8 = "tick_line";
        td.utf8_size = 9u;
        td.x = 10.0f;
        td.y = 10.0f;
        td.viewport_w = 320u;
        td.viewport_h = 240u;
        td.color = EngineColor{1.0f, 1.0f, 1.0f, 1.0f};
        td.shadow_color = EngineColor{0.0f, 0.0f, 0.0f, 0.0f};
        td.layer = 900u;
        (void)s->ui->draw_text(s->host, &td);
    };
    static const auto kDecoupledExtract = [](const EngineServices* s, double) {
        EngineUiTextDraw td{};
        td.struct_size = static_cast<u32>(sizeof(EngineUiTextDraw));
        td.flags = ENGINE_UI_TEXT_FLAG_SHADOW;
        td.utf8 = "extract_line";
        td.utf8_size = 12u;
        td.x = 10.0f;
        td.y = 24.0f;
        td.viewport_w = 320u;
        td.viewport_h = 240u;
        td.color = EngineColor{1.0f, 1.0f, 1.0f, 1.0f};
        td.shadow_color = EngineColor{0.0f, 0.0f, 0.0f, 0.5f};
        td.layer = 901u;
        (void)s->ui->draw_text(s->host, &td);
    };
    static const GameModuleApi kDecoupledApi{
        .abi_version = ENGINE_CONTRACT_ABI_VERSION,
        .struct_size = static_cast<u32>(sizeof(GameModuleApi)),
        .state_schema_version = 1u,
        .flags = ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT,
        .game_id = "decoupled_text_test",
        .game_version = "1.0.0",
        .on_load = nullptr,
        .on_quiesce = nullptr,
        .on_unload = nullptr,
        .on_tick = kDecoupledTick,
        .on_render_extract = kDecoupledExtract,
        .serialize_state = nullptr,
        .deserialize_state = nullptr,
    };
    br.frame.labels.clear();
    REQUIRE(host.LoadStatic([] { return &kDecoupledApi; }));
    host.Tick(1.0 / 60.0);
    CHECK(br.frame.ui_commands.text_draws.size() == 1u);
    CHECK(br.frame.labels.size() == 1u);
    for (int i = 0; i < 4; ++i) {
        host.RenderExtract(0.25 * static_cast<f64>(i));
        CHECK(br.frame.ui_commands.text_draws.size() == 2u);
        CHECK(br.frame.labels.size() == 2u);
    }
    host.Unload();
}

TEST_CASE("engine_contract: FormatFlightInputMask matches contract::kInput* bitmask without offset") {
    CHECK(core::FormatFlightInputMask(contract::kInputNone) == "none");
    CHECK(core::FormatFlightInputMask(contract::kInputUp) == "up");
    CHECK(core::FormatFlightInputMask(contract::kInputDown) == "down");
    CHECK(core::FormatFlightInputMask(contract::kInputLeft) == "left");
    CHECK(core::FormatFlightInputMask(contract::kInputRight) == "right");
    CHECK(core::FormatFlightInputMask(contract::kInputConfirm) == "confirm");
    CHECK(core::FormatFlightInputMask(contract::kInputCancel) == "cancel");
    CHECK(core::FormatFlightInputMask(contract::kInputMenu) == "menu");
    CHECK(core::FormatFlightInputMask(contract::kInputAuxNorth) == "aux_north");
    CHECK(core::FormatFlightInputMask(contract::kInputSave) == "save");
    CHECK(core::FormatFlightInputMask(contract::kInputLoad) == "load");
    CHECK(core::FormatFlightInputMask(contract::kInputRewind) == "rewind");
    CHECK(core::FormatFlightInputMask(contract::kInputReload) == "reload");
    CHECK(core::FormatFlightInputMask(contract::kInputNext) == "next");
    CHECK(core::FormatFlightInputMask(contract::kInputPrevious) == "previous");
    CHECK(core::FormatFlightInputMask(contract::kInputAuxWest) == "aux_west");
    CHECK(core::FormatFlightInputMask(contract::kInputAction) == "action");
    CHECK(core::FormatFlightInputMask(contract::kInputLeader) == "leader");
    CHECK(core::FormatFlightInputMask(contract::kInputLeftTrigger) == "l2");
    CHECK(core::FormatFlightInputMask(contract::kInputRightTrigger) == "r2");
    CHECK(core::FormatFlightInputMask(contract::kInputSelect) == "select");
    CHECK(core::FormatFlightInputMask(contract::kInputLeftStick) == "l3");
    CHECK(core::FormatFlightInputMask(contract::kInputRightStick) == "r3");
    CHECK(core::FormatFlightInputMask(contract::kInputAuxNorth | contract::kInputNext | contract::kInputPrevious |
                                      contract::kInputAuxWest | contract::kInputLeftStick |
                                      contract::kInputRightStick) == "aux_north+next+previous+aux_west+l3+r3");
}

} // namespace
