#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>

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
    bool quiesced_before_unload = false, alloc_ok = false, pod_ok = false;
};
StaticModuleState g_static{};

bool StaticModLoad(const EngineServices* s, bool) {
    if (!engine_validate_services_abi(s)) return false;
    ++g_static.loads;
    void* f = s->frame_alloc(s->host, 256u, 32u);
    void* sc = s->scene_alloc(s->host, 512u, 64u);
    void* t = s->tlsf_alloc(s->host, 1024u, 64u);
    if (t) s->tlsf_free(s->host, t);
    EngineMemoryTelemetry mt{};
    g_static.alloc_ok = f && sc && t && s->memory_telemetry(s->host, &mt) && mt.frame_used > 0u;
    g_static.pod_ok = ServiceEmitPod(s, kTelemetryPodId, TelemetryPod{7u, 42});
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
    if (!st || st->magic != 0u) return false;
    st->magic = kPlayMagic;
    return PlayStorage(s) == st;
}
void PlayTick(const EngineServices* s, f64) {
    if (auto* st = PlayStorage(s)) ++st->ticks;
}
void PlayUnload(const EngineServices* s, bool) {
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

TEST_CASE("engine_contract: abi validation, static lifecycle, event bus, prefix compat, and play storage") {
    SimRuntime world;
    GameHost host{world};
    const EngineServices& svc = host.Services();
    CHECK((engine_validate_services_abi(&svc) && !engine_validate_services_abi(nullptr)));
    auto bad_s = svc;
    bad_s.abi_version = ENGINE_CONTRACT_ABI_VERSION + 1u;
    CHECK_FALSE(engine_validate_services_abi(&bad_s));
    static GameModuleApi bad_m = kValidStatic;
    bad_m.struct_size = 16u;
    CHECK_FALSE(
        (engine_validate_game_module_abi(&bad_m) || host.LoadStatic([]() -> const GameModuleApi* { return &bad_m; })));

    std::vector<TelemetryPod> tels;
    auto st = world.EventsBus().Subscribe<PodBoundaryEvent>([&](const PodBoundaryEvent& ev) {
        if (ev.type_id == kTelemetryPodId && ev.payload.size() == sizeof(TelemetryPod)) {
            TelemetryPod p{};
            std::memcpy(&p, ev.payload.data(), sizeof(p));
            tels.push_back(p);
        }
    });

    g_static = {};
    host.SetActiveLocale("en");
    REQUIRE(host.LoadStatic([] { return &kValidStatic; }));
    ServiceLog(&svc, core::LogChannel::Engine, core::LogLevel::Info, "ok");
    CHECK((host.IsLoaded() && g_static.alloc_ok && g_static.pod_ok && tels.empty()));
    host.Tick(1.0 / 60.0);
    host.RenderExtract(0.375);
    CHECK((g_static.ticks == 1u && g_static.last_alpha == doctest::Approx(0.375) && tels.size() == 1u));
    svc.scene_reset(svc.host, "castle", true);
    CHECK(world.Memory().Telemetry().scene_used == 0u);
    host.Unload();
    CHECK((g_static.quiesces == 1u && g_static.quiesced_before_unload && g_static.unloads == 1u));

    // Prefix compatibility probes.
    auto min_p = svc;
    min_p.struct_size = static_cast<u32>(offsetof(EngineServices, instance_storage));
    CHECK((engine_validate_services_abi(&min_p) && !engine_supports_play(&min_p)));
    auto no_cap = svc;
    no_cap.capability_flags &= ~ENGINE_SERVICE_CAP_DRAW_2D;
    CHECK_FALSE(engine_supports_play(&no_cap));

    // Isolated per-host play storage.
    SimRuntime wa, wb;
    GameHost ha{wa}, hb{wb};
    REQUIRE((ha.LoadStatic(&GetPlayModule) && hb.LoadStatic(&GetPlayModule)));
    ha.Tick(1.0 / 60.0);
    ha.Tick(1.0 / 60.0);
    hb.Tick(1.0 / 60.0);
    CHECK((PlayStorage(&ha.Services()) != PlayStorage(&hb.Services()) && PlayStorage(&ha.Services())->ticks == 2u &&
           PlayStorage(&hb.Services())->ticks == 1u));
    ha.Unload();
    CHECK(PlayStorage(&ha.Services()) == nullptr);
    hb.Unload();
}

TEST_CASE("engine_contract: luau hot-reload rollback and max_script_bytes enforcement") {
    SimRuntime world;
    LuauHost luau{world, LuauQuotas{usize{16} * 1024 * 1024, 50'000}};
    auto& pipe = world.Rules().GetOrCreate<LuauRuleContext>("combat_dmg"_id);
    pipe.AddRule("base"_id, RuleStage::Resolve, 10, [](LuauRuleContext& c, bool&) { c.value *= 2.0; });

    ModScriptSet mod{};
    mod.mod_id = "battle_mod";
    mod.control_luau =
        "saves.set('phase','v1') rules.add('combat_dmg','add','before',1,function(v,c) return v+15,c end)";
    REQUIRE(luau.RunStage2Control(std::array{mod}).has_value());
    CHECK_FALSE(luau.ReloadMod("battle_mod", "saves.set('phase','BAD') error('crash')").has_value());
    CHECK_FALSE(luau.ReloadMod("battle_mod", "while true do end").has_value());
    CHECK(luau.ReloadGeneration("battle_mod") == 0u);

    io::Vfs files;
    files.Add(*io::MakeMemoryMount(
                  {{"mods/b.luau",
                    fixtures::ToBytes("assert(saves.get('phase')=='v1') "
                                      "rules.add('combat_dmg','add','before',1,function(v,c) return v+40,c end)")}}),
              20);
    REQUIRE(luau.ReloadModFromFile("battle_mod", files, "mods/b.luau").has_value());
    LuauRuleContext c2{100.0, "hit", {}};
    REQUIRE((pipe.Execute(c2) && c2.value == doctest::Approx(280.0) && luau.ReloadGeneration("battle_mod") == 1u));

    SimRuntime lw;
    LuauHost lim{lw, LuauQuotas{usize{16} * 1024 * 1024, 50'000, 64u}};
    CHECK(lim.EvalModChunk("m", "big", Str(65u, ' ')).error().message.contains("too large"));
}

TEST_CASE("engine_contract: aura pages copy valid rows atomically and reject malformed submissions") {
    SimRuntime world;
    GameHost host{world};
    auto& br = world.Bridge();
    const auto& svc = host.Services();
    REQUIRE(host.LoadStatic(&GetPlayModule));
    REQUIRE(engine_supports_auras(&svc));
    auto submit = svc.render->submit_auras;
    std::array<AuraSample, 7u> poses{};
    for (u32 i = 0u; i < poses.size(); ++i) {
        auto& row = poses[i];
        row.abi_version = ENGINE_CONTRACT_ABI_VERSION;
        row.struct_size = sizeof(AuraSample);
        row.instance = i + 1u;
        row.owner = i + 1u;
        row.pose[0] = 1.0f;
    }
    REQUIRE(submit(svc.host, poses.data(), 7u) == 1u);
    CHECK(br.frame.auras.Samples().size() == 7u);
    poses[1].owner = 1u;
    CHECK(submit(svc.host, poses.data(), 2u) == 0u);
    CHECK(br.frame.auras.Samples().empty());
    CHECK(submit(svc.host, nullptr, 1u) == 0u);
    CHECK(submit(svc.host, poses.data(), std::numeric_limits<u32>::max()) == 0u);
    auto& first = poses.front();
    first.struct_size--;
    CHECK(submit(svc.host, &first, 1u) == 0u);
    first.struct_size++;
    first.layer[0].radiance[3] = 0.01f;
    first.layer[0].motion[0] = 1.0f;
    first.layer[0].motion[3] = 3.0f;
    first.layer[0].band[1] = 0.25f;
    first.layer[0].segment[3] = -3.0f;
    first.layer[0].shape[2] = 2.0f;
    first.layer[0].shape[3] = 0.75f;
    CHECK(submit(svc.host, &first, 1u) == 0u);
    first.layer[0].shape[0] = 1.0f;
    REQUIRE(submit(svc.host, &first, 1u) == 1u);
    first.guard[1][3] = std::nanf("");
    CHECK(br.frame.auras.Samples()[0].guard[1][3] == 0.0f);
    CHECK(submit(svc.host, &first, 1u) == 0u);
    CHECK(submit(svc.host, nullptr, 0u) == 1u);
}

TEST_CASE("engine_contract: draw_2d, v1.1 subtables, LRU caches, exec_dev_command, and submit_draw_meta") {
    SimRuntime world;
    GameHost host{world};
    auto& br = world.Bridge();
    br.width = 1280u;
    br.height = 720u;
    br.input.held_mask = ENGINE_INPUT_CONFIRM;
    const EngineServices& svc = host.Services();
    const contract::HostServices hs{&svc};

    EngineQuad q{0.1f, 0.2f, 0.3f, 0.4f, {1, 0.5f, 0.25f, 1}, 3u};
    EngineDrawList list{{0.1f, 0.2f, 0.3f, 1}, &q, 1u};
    CHECK_FALSE(svc.draw_2d(svc.host, &list)); // before load
    REQUIRE(host.LoadStatic(&GetPlayModule));
    REQUIRE(svc.draw_2d(svc.host, &list));
    EngineQuad nan_q{std::nanf(""), 0, 1, 1, {1, 1, 1, 1}, 0};
    EngineDrawList bad_l{list.clear_color, &nan_q, 1u};
    CHECK_FALSE((svc.draw_2d(svc.host, &bad_l) || svc.draw_2d(svc.host, nullptr)));

    // v1.1 texture overflow/pitch guards, overbright mesh [0..16], retained mesh, LRU eviction.
    const std::array<u8, 64> dummy{};
    for (auto [w, h, fmt, align] :
         std::array{std::tuple{0x80000000u, 0x80000000u, ENGINE_TEXTURE_FORMAT_RGBA8, u16{1u}},
                    std::tuple{0x10000001u, 1u, ENGINE_TEXTURE_FORMAT_R8_INDEXED, u16{256u}}}) {
        EngineTexture bt{1001u, w, h, dummy.data(), 0u, true};
        bt.format = fmt;
        bt.row_pitch_align = align;
        CHECK_FALSE(hs.Render().UploadTexture(bt));
    }
    const EngineVertex mv[3] = {{{0, 0, 0}, {0, 0}, {2, 4, 16, 1}, {0, 1, 0}},
                                {{1, 0, 0}, {1, 0}, {1, 1, 1, 1}, {0, 1, 0}},
                                {{0, 1, 0}, {0, 1}, {1, 1, 1, 1}, {0, 1, 0}}};
    const u32 mi[3]{0, 1, 2};
    EngineMesh m{};
    m.vertices = mv;
    m.vertex_count = 3u;
    m.indices = mi;
    m.index_count = 3u;
    REQUIRE(hs.Render().DrawMeshes(&m, 1u));
    EngineVertex tb = mv[0];
    tb.color.r = 16.5f;
    EngineMesh bm = m;
    bm.vertices = &tb;
    bm.vertex_count = 1u;
    bm.indices = nullptr;
    bm.index_count = 0u;
    CHECK_FALSE(hs.Render().DrawMeshes(&bm, 1u));

    br.track_retired_meshes = true;
    const u64 mh = hs.Render().CreateMesh(m);
    REQUIRE(mh != 0u);
    hs.Render().DestroyMesh(mh);
    CHECK((br.retained_meshes.empty() && br.retired_mesh_ids == std::vector<u64>{mh}));

    // submit_draw_meta validation & backward compatibility.
    EngineDrawMeta item{};
    item.struct_size = static_cast<u32>(sizeof(EngineDrawMeta));
    item.draw_id = 101u;
    item.render_class = static_cast<u8>(contract::RenderClass::Terrain);
    item.flags = contract::kDrawMetaFlagGrounded;
    CHECK(hs.Render().SupportsDrawMeta());
    REQUIRE((hs.Render().SubmitDrawMeta(&item, 1u) && br.frame.draw_meta.size() == 1u));
    contract::GameInput gi_wrap{};
    CHECK((hs.Runtime().FrameIndex() == 0u && hs.Presentation().ReadInput(&gi_wrap) &&
           hs.Presentation().Draw2D(&list) && !hs.Presentation().SubmitHUD(nullptr)));
    (void)hs.Render().SetPalette(1u, nullptr, 0u);
    (void)hs.Render().DrawSprites(nullptr, 0u);
    (void)hs.Render().DrawRetainedMeshes(nullptr, 0u);
    (void)hs.Render().CaptureBackdrop(0u);
    (void)hs.Audio().AttachSynth("noop", nullptr, nullptr);
    (void)hs.Audio().SetVoiceParams(0u, 1.0f, 0.0f, 1.0f, nullptr, false);
    (void)hs.UI().SupportsDrawText();
    const contract::UiTextDraw td{};
    (void)hs.UI().DrawText(td);
    contract::VideoFrame vf{};
    (void)hs.Video().ReadFrame(0u, &vf);
    EngineDrawMeta bad_item = item;
    bad_item.support_y = std::nanf("");
    CHECK_FALSE(hs.Render().SubmitDrawMeta(&bad_item, 1u));
    bad_item.support_y = 0.0f;
    bad_item.render_class = 255u;
    CHECK_FALSE(hs.Render().SubmitDrawMeta(&bad_item, 1u));
    REQUIRE((hs.Render().SubmitDrawMeta(nullptr, 0u) && br.frame.draw_meta.empty()));

    EngineRender old_r = *svc.render;
    old_r.struct_size = static_cast<u32>(offsetof(EngineRender, submit_draw_meta));
    EngineServices old_s = svc;
    old_s.render = &old_r;
    CHECK_FALSE(contract::SupportsDrawMeta(&old_s));
    host.Unload();

    // v1.1 exec_dev_command single-invocation oversized reply guard.
    static u32 g_calls = 0u;
    static const GameModuleApi v11_mod = [] {
        GameModuleApi a{};
        a.abi_version = ENGINE_CONTRACT_ABI_VERSION;
        a.struct_size = static_cast<u32>(sizeof(GameModuleApi));
        a.state_schema_version = 1u;
        a.game_id = "v11";
        a.game_version = "1.0.0";
        a.on_load = &PlayLoad;
        a.on_unload = &PlayUnload;
        a.on_tick = &PlayTick;
        a.exec_dev_command = [](const EngineServices*, EngineStrView c, char* o, usize cap, usize* sz) {
            ++g_calls;
            const usize len = (StrView{c.utf8, c.size} == "ok") ? 8192u : 131072u;
            *sz = len;
            if (cap >= len && o) std::memset(o, 'A', len);
            return true;
        };
        return a;
    }();
    g_calls = 0u;
    REQUIRE(host.LoadStatic([] { return &v11_mod; }));
    Str reply;
    CHECK((host.ExecDevCommand("ok", reply) && reply.size() == 8192u && g_calls == 1u));
    CHECK((!host.ExecDevCommand("huge", reply) && reply.empty() && g_calls == 2u));
    host.Unload();
}

} // namespace
