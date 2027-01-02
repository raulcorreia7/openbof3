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

TEST_CASE("engine_contract: frame and scene arenas commit on demand within configured reserves") {
    SimRuntime world;
    GameHost host{world};
    const auto& svc = host.Services();
    auto& frame = world.FrameArena().Current();
    auto& scene = world.SceneArena();
    constexpr usize kScale = ENGINE_SIM_ARENA_SCALE;
    CHECK(frame.Reserved() == kScale * kDefaultFrameReservePerBuffer);
    CHECK(world.FrameArena().Previous().Reserved() == frame.Reserved());
    CHECK(scene.Reserved() == kScale * kDefaultAreaReserveBytes);
    CHECK((frame.Committed() == 0u && scene.Committed() == 0u));

    // Fill the original reserves without touching every page, then cross each boundary via the ABI.
    REQUIRE(frame.AllocBytesNoZero(kDefaultFrameReservePerBuffer) != nullptr);
    REQUIRE(scene.AllocBytesNoZero(kDefaultAreaReserveBytes) != nullptr);
    CHECK((svc.frame_alloc(svc.host, 1u, 1u) != nullptr) == (kScale > 1u));
    CHECK((svc.scene_alloc(svc.host, 1u, 1u) != nullptr) == (kScale > 1u));
    CHECK(svc.frame_alloc(svc.host, frame.Reserved() - frame.Used() + 1u, 1u) == nullptr);
    CHECK(svc.scene_alloc(svc.host, scene.Reserved() - scene.Used() + 1u, 1u) == nullptr);
    svc.scene_reset(svc.host, "test", true);
    CHECK(scene.Committed() == 0u);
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
    SimRuntime wa;
    SimRuntime wb;
    GameHost ha{wa};
    GameHost hb{wb};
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

TEST_CASE("engine_contract: submitted material maps outlive an idle texture under cache pressure") {
    SimRuntime world;
    GameHost host{world};
    REQUIRE(host.LoadStatic(&GetPlayModule));
    const contract::HostServices hs{&host.Services()};
    auto& br = world.Bridge();
    const std::array<u8, 4> dummy{};
    EngineDrawMeta item{};
    item.struct_size = sizeof(item);
    br.texture_cache.max_entries = 4u;
    for (u64 id = 1u; id <= 4u; ++id) {
        REQUIRE(hs.Render().UploadTexture({id, 1u, 1u, dummy.data(), 4u, true}));
    }
    item.normal_tex_id = 1u;
    item.orm_tex_id = 2u;
    item.emissive_tex_id = 3u;
    REQUIRE(hs.Render().SubmitDrawMeta(&item, 1u));
    REQUIRE(hs.Render().UploadTexture({5u, 1u, 1u, dummy.data(), 4u, true}));
    CHECK_FALSE(br.texture_cache.by_id.contains(4u));
    CHECK(br.texture_cache.by_id.size() == 4u);
}

TEST_CASE("engine_contract: resubmitted meshes track edits to geometry and material in reused buffers") {
    SimRuntime world;
    GameHost host{world};
    REQUIRE(host.LoadStatic(&GetPlayModule));
    const contract::HostServices hs{&host.Services()};
    auto& br = world.Bridge();
    constexpr u32 kLastVertex = 256u;
    std::array<EngineVertex, kLastVertex + 1u> vertices{};
    vertices.front().color = {2, 4, 16, 1};
    vertices[1].position.x = 1.0f;
    vertices.back().position.y = 1.0f;
    std::array<u32, 3> indices{0u, 1u, kLastVertex};
    EngineMesh m{};
    m.vertices = vertices.data();
    m.vertex_count = vertices.size();
    m.indices = indices.data();
    m.index_count = indices.size();
    REQUIRE(hs.Render().DrawMeshes(&m, 1u));
    m.palette_id = 12u;
    m.palette_row = 4u;
    m.flash = true;
    REQUIRE(hs.Render().DrawMeshes(&m, 1u));
    auto& meshes = br.frame.world_meshes;
    REQUIRE(meshes.size() == 1u);
    CHECK((meshes[0].palette_id == 12u && meshes[0].palette_row == 4u && meshes[0].flash));
    vertices.back().position.y = 2.0f;
    indices = {0u, kLastVertex, 1u};
    REQUIRE(hs.Render().DrawMeshes(&m, 1u));
    CHECK((meshes[0].vertices.back().position.y == 2.0f && meshes[0].indices.back() == 1u));
    vertices.back().color.r = 16.5f;
    CHECK_FALSE(hs.Render().DrawMeshes(&m, 1u));
    CHECK(meshes.empty());

    vertices.back().color.r = 1.0f;
    br.track_retired_meshes = true;
    const u64 mh = hs.Render().CreateMesh(m);
    REQUIRE(mh != 0u);
    hs.Render().DestroyMesh(mh);
    CHECK((br.retained_meshes.empty() && br.retired_mesh_ids == std::vector<u64>{mh}));
}

TEST_CASE("engine_contract: hosts without UI consumers retain play and frame HUD services") {
    SimRuntime world;
    world.Bridge().collect_ui_commands = false;
    GameHost host{world};
    REQUIRE(host.LoadStatic(&GetPlayModule));
    const auto& services = host.Services();
    CHECK((services.ui == nullptr && (services.capability_flags & contract::kServiceCapUI) == 0u));
    CHECK_FALSE(contract::HostServices{&services}.UI().ShowScreen("preview"));
    CHECK_FALSE(engine_supports_ui_actions(&services));
    CHECK_FALSE(engine_supports_replaced_ui_screens(&services));
    CHECK_FALSE(engine_supports_ui_draw_text(&services));
    CHECK(engine_supports_frame_hud(&services));
    host.Tick(1.0 / 60.0);
    CHECK(PlayStorage(&services)->ticks == 1u);
}

TEST_CASE("engine_contract: UI bindings own their strings and clear prior values after consumption") {
    SimRuntime world;
    GameHost host{world};
    REQUIRE(host.LoadStatic(&GetPlayModule));
    const contract::HostServices hs{&host.Services()};
    auto& commands = world.Bridge().frame.ui_commands;
    Str text = "A label stored across the module boundary";
    REQUIRE(hs.UI().SetValue("preview.label", {contract::kUIText, false, 0, 0.0, text.c_str()}));
    text[0] = 'B';
    REQUIRE(commands.bindings.size() == 1u);
    CHECK(commands.bindings[0].text == "A label stored across the module boundary");
    commands.ClearBindings();
    CHECK(commands.bindings.empty());
    REQUIRE(hs.UI().SetValue("preview.count", {contract::kUIInt, false, 7, 0.0, nullptr}));
    REQUIRE(commands.bindings.size() == 1u);
    const auto& binding = commands.bindings.front();
    CHECK((binding.kind == UIBindingUpdate::Kind::Int && binding.key == "preview.count" && binding.integer == 7));
    CHECK(binding.text.empty());
}

TEST_CASE("engine_contract: draw_2d, v1.1 subtables, exec_dev_command, and submit_draw_meta") {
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

    // v1.1 texture overflow/pitch guards.
    const std::array<u8, 64> dummy{};
    for (auto [w, h, fmt, align] :
         std::array{std::tuple{0x80000000u, 0x80000000u, ENGINE_TEXTURE_FORMAT_RGBA8, u16{1u}},
                    std::tuple{0x10000001u, 1u, ENGINE_TEXTURE_FORMAT_R8_INDEXED, u16{256u}}}) {
        EngineTexture bt{1001u, w, h, dummy.data(), 0u, true};
        bt.format = fmt;
        bt.row_pitch_align = align;
        CHECK_FALSE(hs.Render().UploadTexture(bt));
    }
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
    Str reply = "stale";
    CHECK_FALSE(host.QueryDomainJson("world", reply));
    CHECK(reply.empty());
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
        a.query_domain_json = [](const EngineServices*, EngineStrView c, char* out, usize cap, usize* size) {
            const StrView domain{c.utf8, c.size};
            if (domain == "unknown") return false;
            *size = domain == "growing" ? cap + 1u : 8192u;
            if (cap >= *size) std::memset(out, 'Q', *size);
            return true;
        };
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
    REQUIRE(host.QueryDomainJson("large", reply));
    CHECK(reply == Str(8192u, 'Q'));
    CHECK_FALSE(host.QueryDomainJson("growing", reply));
    CHECK(reply.empty());
    bool visited = false;
    CHECK_FALSE(host.VisitDomainJson("unknown", [&](StrView) { visited = true; }));
    CHECK_FALSE(visited);
    CHECK((host.ExecDevCommand("ok", reply) && reply.size() == 8192u && g_calls == 1u));
    CHECK((!host.ExecDevCommand("huge", reply) && reply.empty() && g_calls == 2u));
    host.Unload();
}

TEST_CASE("engine_contract: canonical world_camera, retained materials, and wrapped draw_text") {
    SimRuntime world;
    GameHost host{world};
    auto& br = world.Bridge();
    const auto& svc = host.Services();
    REQUIRE(host.LoadStatic(&GetPlayModule));

    const contract::HostServices hs{&svc};
    REQUIRE(contract::SupportsWorldCamera(&svc));
    REQUIRE(contract::SupportsMaterials(&svc));

    // Canonical EngineWorldCamera acceptance & malformed rejection.
    EngineWorldCamera cam{};
    cam.abi_version = ENGINE_CONTRACT_ABI_VERSION;
    cam.struct_size = static_cast<u32>(sizeof(EngineWorldCamera));
    cam.projection_kind = ENGINE_PROJECTION_PERSPECTIVE_FINITE_REVERSE_Z;
    cam.flags = ENGINE_WORLD_CAMERA_FLAG_ALLOW_WIDESCREEN;
    cam.position = {1.5f, 4.0f, 9.25f};
    cam.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
    cam.vfov_rad = 0.78539816f;
    cam.aspect_override = 16.0f / 9.0f;
    cam.near_m = 0.25f;
    cam.far_m = 200.0f;
    cam.cut_epoch = 7u;
    REQUIRE(svc.render->set_world_camera(svc.host, &cam));
    CHECK(br.frame.camera.active);
    CHECK(br.frame.camera.has_world_position);
    CHECK(br.frame.camera.position.x == doctest::Approx(1.5f));
    CHECK(br.frame.camera.position.y == doctest::Approx(4.0f));
    CHECK(br.frame.camera.position.z == doctest::Approx(9.25f));
    CHECK(br.frame.camera.aspect_override == doctest::Approx(16.0f / 9.0f));
    CHECK(br.frame.camera.cut_epoch == 7u);
    CHECK(br.frame.camera.focal_length == doctest::Approx(1.0f / std::tan(0.5f * cam.vfov_rad)));

    EngineWorldCamera bad_cam = cam;
    bad_cam.orientation = {0.0f, 0.0f, 0.0f, 0.0f};
    CHECK_FALSE(svc.render->set_world_camera(svc.host, &bad_cam));
    bad_cam = cam;
    bad_cam.vfov_rad = 0.0f;
    CHECK_FALSE(svc.render->set_world_camera(svc.host, &bad_cam));
    bad_cam = cam;
    bad_cam.near_m = 250.0f;
    CHECK_FALSE(svc.render->set_world_camera(svc.host, &bad_cam));
    bad_cam = cam;
    bad_cam.position.x = std::nanf("");
    CHECK_FALSE(svc.render->set_world_camera(svc.host, &bad_cam));

    // Retained EngineMaterialHandle lifecycle.
    EngineMaterialDesc mat{};
    mat.abi_version = ENGINE_CONTRACT_ABI_VERSION;
    mat.struct_size = static_cast<u32>(sizeof(EngineMaterialDesc));
    mat.base_color_tex = 42u;
    mat.metallic = 0.1f;
    mat.roughness = 0.65f;
    mat.ior = 1.5f;
    mat.alpha_mode = ENGINE_MATERIAL_ALPHA_MASK;
    mat.alpha_cutoff = 0.5f;
    const EngineMaterialHandle mh = svc.render->create_material(svc.host, &mat);
    REQUIRE(mh != 0u);
    const auto mat_it = br.retained_materials.find(mh);
    REQUIRE(mat_it != br.retained_materials.end());
    CHECK(mat_it->second.base_color_tex == 42u);
    CHECK(mat_it->second.roughness == doctest::Approx(0.65f));
    svc.render->destroy_material(svc.host, mh);
    CHECK(br.retained_materials.find(mh) == br.retained_materials.end());

    EngineMaterialDesc bad_mat = mat;
    bad_mat.roughness = std::nanf("");
    CHECK(svc.render->create_material(svc.host, &bad_mat) == 0u);

    // Prefix compatibility probe for older EngineRender tables.
    EngineRender old_r = *svc.render;
    old_r.struct_size = static_cast<u32>(offsetof(EngineRender, set_world_camera));
    EngineServices old_s = svc;
    old_s.render = &old_r;
    CHECK_FALSE(contract::SupportsWorldCamera(&old_s));
    CHECK_FALSE(contract::SupportsMaterials(&old_s));

    // Multi-line DrawText uses stack-backed WrapTextLinesInto cleanly.
    const StrView wrapped_text = "One two three four five six";
    contract::UiTextDraw td{};
    td.struct_size = static_cast<u32>(sizeof(contract::UiTextDraw));
    td.utf8 = wrapped_text.data();
    td.utf8_size = wrapped_text.size();
    td.x = 16.0f;
    td.y = 24.0f;
    td.box_width = 64.0f;
    td.box_height = 60.0f;
    td.viewport_w = 320u;
    td.viewport_h = 240u;
    td.font_scale = 1.0f;
    td.color = {1.0f, 1.0f, 1.0f, 1.0f};
    td.flags = contract::kUiTextFlagWrap;
    td.layer = 100u;
    br.frame.labels.clear();
    REQUIRE(hs.UI().DrawText(td));
    CHECK(br.frame.labels.size() >= 2u);
    host.Unload();
}

} // namespace
