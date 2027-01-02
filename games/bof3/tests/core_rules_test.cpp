#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/core/scenario_state.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/party/personal_actions.hpp>
#include <bof3/systems/party/progression_rules.hpp>
#include <engine/core/save_share.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#ifdef TEST_MODERN_MODULE_PATH
  #include <engine/core/jobs/jobs.hpp>
  #include <engine/core/json/json.hpp>
  #include <engine/core/utf8.hpp>
  #include <engine/modding/provider_mount.hpp>
  #include <engine/platform/fs/source_mount.hpp>
  #include <engine/sim/module/host_vfs_bridge.hpp>

  #include <fixtures/test_helpers.hpp>
  #include <sdk/game_api.hpp>
#endif

#include <algorithm>
#include <array>
#include <cstdlib>
#include <doctest/doctest.h>
#include <format>
#include <limits>
#include <numbers>
#include <ranges>
#include <span>
#include <vector>

namespace {

using namespace bof3;

#ifdef TEST_MODERN_MODULE_PATH
bool MountTestDisc(io::AsyncVFS& vfs) {
    const auto* disc = std::getenv("BOF3_DISC");
    if (!disc || !*disc) {
        MESSAGE("BOF3_DISC not set, skipping mounted game module checks");
        return false;
    }
    auto source = platform::MakeSourceMount(::core::PathFromUtf8(disc));
    REQUIRE(source);
    vfs.AddMount(modding::MakePrefixedMount("disc", std::move(*source)));
    return true;
}

  #ifdef TEST_CAMPAIGN_MODULE_PATH
TEST_CASE("Campaign reload and rollback retain the mounted scene and simulation state") {
    ::core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    if (!MountTestDisc(vfs)) return;
    sim::SimRuntime runtime;
    sim::GameHost host{runtime, &jobs};
    auto& bridge = runtime.Bridge();
    sim::BindBridgeVfs(bridge, vfs);
    REQUIRE(host.LoadDynamic(TEST_CAMPAIGN_MODULE_PATH));
    const auto dt = 1.0 / host.NativeTickHz();
    for (u32 tick = 0; tick < 840; ++tick) {
        runtime.BeginFrame(dt);
        host.Tick(dt);
        runtime.EndFrame();
        bridge.frame.pcm_buffer.clear();
    }
    ::core::Str prior;
    ::core::Str restored;
    REQUIRE(host.QueryDomainJson("oracle", prior));
    REQUIRE(prior.contains("\"Title\""));
    CHECK_FALSE(host.ReloadDynamic(TEST_CAMPAIGN_MODULE_PATH, "unavailable_game_entry"));
    REQUIRE(host.IsLoaded());
    REQUIRE(host.QueryDomainJson("oracle", restored));
    CHECK(restored == prior);
    REQUIRE(host.ReloadDynamic(TEST_CAMPAIGN_MODULE_PATH));
    REQUIRE(host.QueryDomainJson("oracle", restored));
    CHECK(restored == prior);
    host.Tick(dt);
    REQUIRE(host.QueryDomainJson("oracle", restored));
    CHECK(restored.contains("\"Title\""));
    CHECK(restored != prior);
}
  #endif

void CheckRejectedBattles(sim::GameHost& host) {
    ::core::Str reply;
    for (const auto* invalid : {
             "75 198 2",
             "75 198 2 86 -1",
             "75 198 2 86 1 2",
             "65536 198 2 86",
             "75 4294967296 2 86",
             "24 79 2 86",
             "24 198 2 86",
             "75 198 11 86",
             "75 198 99 86",
             "75 198 2 999",
             "75 198 2 93",
         }) {
        CAPTURE(invalid);
        REQUIRE(host.ExecDevCommand(::core::Str{"preview_battle "} + invalid, reply));
        CHECK(reply.starts_with("err:"));
    }
}

void CheckBarrierLifetime(sim::GameHost& host, sim::HostBridge& bridge) {
    bridge.input.pressed_mask = sim::HostInputNone;
    const auto dt = 1.0 / host.NativeTickHz();
    host.Tick(dt);
    host.RenderExtract(0.0);
    CHECK(bridge.frame.vfx_cues.size() == 2u);
    CHECK(bridge.frame.local_lights.size() == 2u);
    constexpr u32 kBarrierTicks = 224u;
    for (u32 age = 2u; age < kBarrierTicks; ++age) host.Tick(dt);
    host.RenderExtract(0.0);
    CHECK(bridge.frame.vfx_cues.size() == 1u);
    REQUIRE(bridge.frame.local_lights.size() == 1u);
    const auto& ward = bridge.frame.local_lights.front();
    const auto receives_ward = [&](const auto& vertex) {
        const auto dx = vertex.position.x - ward.x;
        const auto dy = vertex.position.y - ward.y;
        const auto dz = vertex.position.z - ward.z;
        return dx * dx + dy * dy + dz * dz < ward.radius * ward.radius;
    };
    CHECK(std::ranges::any_of(bridge.frame.world_meshes,
                              [&](const auto& mesh) { return std::ranges::any_of(mesh.vertices, receives_ward); }));
    host.Tick(dt);
    host.RenderExtract(0.0);
    CHECK(bridge.frame.vfx_cues.empty());
    CHECK(bridge.frame.local_lights.empty());
}

void CheckBattlePreview(sim::GameHost& host, sim::HostBridge& bridge) {
    ::core::Str reply;
    REQUIRE(host.ExecDevCommand("preview_battle 3 2 7 91 777 --json", reply));
    CHECK(reply.contains(R"("name":"Ryu","hp":20,"ap":11)"));
    REQUIRE(host.ExecDevCommand("preview_battle 75 198 2 86 777 --json", reply));
    REQUIRE(reply.contains(R"("ok":true)"));
    CHECK(reply.contains(R"("name":"Garr","hp":99,"ap":7)"));
    CHECK(reply.contains(R"("name":"Angler","hp":3000)"));
    const auto step = [&](u32 input) {
        bridge.input.pressed_mask = input;
        host.Tick(1.0 / host.NativeTickHz());
        host.RenderExtract(0.0);
    };
    step(sim::HostInputDown);
    // Scene_RunAnglerFight anchors the formation at (34, 26.5). Garr's lane crosses a sloped triangle.
    constexpr sdk::Float3 kTrigger{34.0f, 3.5f, 26.5f};
    constexpr sdk::Float3 kGarr{31.6f, 3.2375f, 23.8f};
    constexpr ::core::f32 kFieldDistance = 4500.0f / 128.0f;
    constexpr ::core::f32 kFieldFocal = 1000.0f / 120.0f;
    CHECK(bridge.frame.camera.distance == doctest::Approx(kFieldDistance));
    CHECK(bridge.frame.camera.focal_length == doctest::Approx(kFieldFocal));
    const auto& target = bridge.frame.camera.target;
    CHECK(target.x == kTrigger.x);
    CHECK(target.y == kTrigger.y);
    constexpr ::core::f32 kEntryZ = 25.5f;
    CHECK(target.z == kEntryZ);
    constexpr double kYaw = std::numbers::pi / 4.0;
    constexpr double kPitch = -std::numbers::pi * (0.5 - 682.0 / 2048.0);
    constexpr sdk::Float3 kAngler{29.0f, 3.0f, kEntryZ};
    CHECK(bridge.frame.camera.angles.z == doctest::Approx(kYaw));
    CHECK(bridge.frame.camera.angles.x == doctest::Approx(kPitch));
    REQUIRE(bridge.frame.world_sprites.size() == 2u);
    CHECK(bridge.frame.world_sprites.front().position.x == kTrigger.x);
    CHECK(bridge.frame.world_sprites.front().position.z == kTrigger.z);
    CHECK(bridge.frame.world_sprites.back().position.x == kAngler.x);
    CHECK(bridge.frame.world_sprites.back().position.y == kAngler.y);
    CHECK(bridge.frame.world_sprites.back().position.z == kAngler.z);
    host.SetPreviewReframing(true);
    host.RenderExtract(0.0);
    CHECK(bridge.frame.camera.angles.z < 0.0f);
    CHECK(bridge.frame.camera.target.z == kTrigger.z);
    const auto& sprites = bridge.frame.world_sprites;
    REQUIRE(sprites.size() == 2u);
    for (const auto& actor : sprites) {
        const auto& textures = bridge.frame.textures;
        const auto atlas = std::ranges::find(textures, actor.texture_id, &sim::SceneTexture::id);
        REQUIRE(atlas != textures.end());
        REQUIRE(atlas->format == sdk::kTextureFormatRGBA8);
        REQUIRE(atlas->rgba8.size() >= 4u);
        const auto alpha = std::span{atlas->rgba8}.subspan(3u) | std::views::stride(4);
        CHECK(std::ranges::contains(alpha, ::core::byte{}));
        CHECK(std::ranges::any_of(alpha, [](auto a) { return a != ::core::byte{}; }));
    }
    CHECK(sprites.front().position.x == doctest::Approx(kGarr.x));
    CHECK(sprites.front().position.y == doctest::Approx(kGarr.y));
    CHECK(sprites.front().position.z == doctest::Approx(kGarr.z));
    CHECK(sprites.back().position.y == kTrigger.y);
    host.SetPreviewReframing(false);
    std::vector<::core::byte> start;
    std::vector<::core::byte> replay;
    u32 version{};
    REQUIRE(host.SaveModuleState(version, start));
    CheckRejectedBattles(host);
    REQUIRE(host.SaveModuleState(version, replay));
    CHECK(replay == start);
    step(sim::HostInputConfirm);
    CHECK(bridge.frame.vfx_cues.size() == 2u);
    CHECK(bridge.frame.local_lights.size() == 2u);
    REQUIRE(host.ExecDevCommand("battle_status", reply));
    CHECK(reply.contains(R"("round":2)"));
    CHECK(reply.contains(R"("hp":89,"ap":3)"));
    std::vector<::core::byte> after;
    REQUIRE(host.SaveModuleState(version, after));
    CheckBarrierLifetime(host, bridge);
    REQUIRE(host.ExecDevCommand("preview_area 3", reply));
    REQUIRE(host.RestoreModuleState(version, start));
    host.RenderExtract(0.0);
    CHECK(bridge.frame.camera.target.z == kEntryZ);
    REQUIRE(host.ReloadDynamic(TEST_MODERN_MODULE_PATH));
    step(sim::HostInputConfirm);
    REQUIRE(host.SaveModuleState(version, replay));
    CHECK(replay == after);
    REQUIRE(host.ExecDevCommand("preview_battle 3 2 0 91 777", reply));
    REQUIRE(host.QueryDomainJson("battle", reply));
    CHECK(reply.contains(R"("cursor":0)"));
    step(sim::HostInputDown | sim::HostInputConfirm);
    REQUIRE(host.QueryDomainJson("battle", reply));
    CHECK(reply.contains(R"("name":"Ripper","hp":4)"));
    CHECK(bridge.frame.camera.target.z == 0.0f);
    REQUIRE(bridge.frame.vfx_cues.size() == 1u);
    CHECK(bridge.frame.vfx_cues.front().motif_id == 5u);
    const auto hit = bridge.frame.vfx_cues.front();
    REQUIRE(host.ExecDevCommand("preview_battle 3 2 4 91 777", reply));
    step(sim::HostInputDown | sim::HostInputConfirm);
    REQUIRE(host.QueryDomainJson("battle", reply));
    CHECK(reply.contains(R"("name":"Ripper","hp":0)"));
    REQUIRE(bridge.frame.vfx_cues.size() == 1u);
    CHECK(bridge.frame.vfx_cues.front().x == hit.x);
    CHECK(bridge.frame.vfx_cues.front().y == hit.y);
    REQUIRE(bridge.frame.local_lights.size() == 1u);
    step(sim::HostInputNone);
    REQUIRE(bridge.frame.vfx_cues.size() == 1u);
    CHECK(bridge.frame.vfx_cues.front().x == hit.x);
    CHECK(bridge.frame.vfx_cues.front().y == hit.y);
    CHECK(bridge.frame.local_lights.size() == 1u);
}

void CheckVertexEditing(const auto& command, const auto& positions) {
    // The Dauna crystal has shared corners across several textured faces.
    REQUIRE(command("field_camera 99.5 13") == "ok: field_camera");
    const auto original = positions();
    constexpr auto kGeometry = "field_geometry 0";
    constexpr auto kProject = "field_project 99.5 3 13 0";
    constexpr auto kPick = "field_pick 0.5 0.5";
    const auto source = command(kGeometry);
    const auto geometry = ::core::json::ParseText(source);
    REQUIRE(geometry);
    const auto picked = ::core::json::ParseText(command(kPick));
    REQUIRE(picked);
    const auto vertex = picked->find("vertex")->AsU64().value();
    const auto triangle = picked->find("triangle")->AsU64().value();
    const auto& face = geometry->find("triangles")->AsArray()->at(triangle);
    REQUIRE(std::ranges::any_of(*face.AsArray(), [vertex](const auto& v) { return v.AsU64() == vertex; }));
    const auto& point = geometry->find("vertices")->AsArray()->at(vertex);
    const auto xyz = [&](auto key) { return static_cast<::core::f32>(point.find(key)->AsF64().value()); };
    const std::array old{xyz("x"), xyz("y"), xyz("z")};
    const auto copies = std::ranges::count(original, old);
    REQUIRE(copies > 1);
    const auto bounds = command(kProject);
    const auto edit = std::format("field_vertex 0 {}", vertex);
    constexpr auto kRaise = 4.f;
    const auto moved =
        ::core::json::ParseText(command(std::format("{} {} {} {}", edit, old.front(), old[1] + kRaise, old.back())));
    REQUIRE(moved);
    CHECK(moved->find("local")->AsArray()->back().AsF64() == point.find("original")->AsArray()->back().AsF64());
    const auto changed = positions();
    CHECK(std::ranges::count(changed, std::array{old.front(), old[1] + kRaise, old.back()}) == copies);
    CHECK(command(kProject) != bounds);
    CHECK(::core::json::ParseText(command(kPick))->find("vertex")->AsU64() != vertex);
    for (const auto* invalid : {"field_geometry 0 9999", "field_vertex 0 9999 reset", "field_vertex 0 1 local 0 129 0",
                                "field_vertex 0 1 0 nan 1", "field_vertex 0 1 reset extra"})
        CHECK(command(invalid).starts_with("err:"));
    CHECK(positions() == changed);
    CHECK_FALSE(command(edit + " reset").starts_with("err:"));
    CHECK(positions() == original);
    CHECK(command(kGeometry) == source);
    CHECK(command(kProject) == bounds);
    CHECK_FALSE(command(edit + " local 0 1 0").starts_with("err:"));
    CHECK(positions() != original);
    CHECK(command("field_vertex 0 reset") == "{}");
    CHECK(positions() == original);
    REQUIRE(command("field_camera reset") == "ok: field_camera");
}

void CheckFieldEditing(sim::GameHost& host, sim::HostBridge& bridge) {
    ::core::Str result;
    const auto command = [&](::core::StrView text) {
        REQUIRE(host.ExecDevCommand(text, result));
        return result;
    };
    const auto info = [&](u32 offset) {
        const auto page = ::core::json::ParseText(command(std::format("field_info {}", offset)));
        REQUIRE(page);
        return *page;
    };
    const auto positions = [&] {
        host.RenderExtract(1.0);
        std::vector<std::array<::core::f32, 3u>> values;
        for (const auto& mesh : bridge.frame.world_meshes) {
            for (const auto& v : mesh.vertices) values.push_back({v.position.x, v.position.y, v.position.z});
        }
        return values;
    };
    REQUIRE(command("preview_area 24") == "ok: area 24");
    CheckVertexEditing(command, positions);
    const auto first = info(0u);
    const auto width = static_cast<u32>(first.find("width")->AsU64().value());
    const auto height = static_cast<u32>(first.find("height")->AsU64().value());
    CHECK(first.find("next")->AsU64() == first.find("cells")->AsArray()->size());
    const auto cells = width * height;
    const auto original = positions();
    u32 version{};
    std::vector<::core::byte> clean;
    std::vector<::core::byte> edited;
    REQUIRE(host.SaveModuleState(version, clean));
    const auto camera = bridge.frame.camera;
    const auto projection = ::core::json::ParseText(
        command(std::format("field_project {} {} {}", camera.target.x, camera.target.y, camera.target.z)));
    REQUIRE(projection);
    REQUIRE(projection->find("origin"));
    const auto& center = *projection->find("origin")->AsArray();
    CHECK(center.front().AsF64().value() == doctest::Approx(0.5));
    CHECK(center.back().AsF64().value() == doctest::Approx(0.5));
    REQUIRE(projection->find("actors"));
    CHECK(std::ranges::any_of(*projection->find("actors")->AsArray(), [](const auto& actor) {
        return actor.find("party") && actor.find("party")->AsBool().value_or(false);
    }));
    CHECK(command("field_pick 0.5 0.5") == R"({"x":102,"z":18})");
    constexpr ::core::f32 kFocusX = 101.5f;
    constexpr ::core::f32 kFocusZ = 15.0f;
    CHECK(command(std::format("field_camera {} {}", kFocusX, kFocusZ)) == "ok: field_camera");
    host.RenderExtract(1.0);
    CHECK(bridge.frame.camera.target.x == kFocusX);
    CHECK(bridge.frame.camera.target.z == kFocusZ);
    CHECK(bridge.frame.camera.angles.z == camera.angles.z);
    REQUIRE(host.SaveModuleState(version, edited));
    CHECK(edited == clean);
    CHECK(command("field_camera reset") == "ok: field_camera");
    host.RenderExtract(1.0);
    CHECK(bridge.frame.camera.target.x == camera.target.x);
    CHECK(bridge.frame.camera.target.z == camera.target.z);
    const auto models = info(cells);
    REQUIRE_FALSE(models.find("models")->AsArray()->empty());
    const auto& model = models.find("models")->AsArray()->front();
    const auto id = model.find("id")->AsU64().value();
    for (const auto* cmd : {"field_pick 1.01 0", "field_project 1 1 nan", "field_camera nan 0", "field_camera 0 999",
                            "field_camera 1 1 extra", "field_height 0 0 inf", "field_height 102 18 2.4",
                            "field_height -1 0 2", "field_model 999999 2 3 4 5 1", "field_model 0 2 3 4 nan 1"})
        CHECK(command(cmd).starts_with("err:"));
    CHECK(positions() == original);
    constexpr u32 kWalkwayX = 102u;
    constexpr u32 kWalkwayZ = 18u;
    const auto offset = kWalkwayZ * width + kWalkwayX;
    const auto tile = info(offset).find("cells")->AsArray()->front();
    const auto raised = tile.find("y")->AsF64().value() + 0.125;
    CHECK(command(std::format("field_height {} {} {}", kWalkwayX, kWalkwayZ, raised)) == "ok: field_height");
    CHECK(info(offset).find("cells")->AsArray()->front().find("y")->AsF64() == raised);
    const auto changed = positions();
    CHECK(changed != original);
    CHECK(command(std::format("field_model {} 100 1 11 45 1.25", id)) == "ok: field_model");
    const auto moved = info(cells).find("models")->AsArray()->front();
    CHECK(moved.find("yaw")->AsF64() == 45.0);
    CHECK(moved.find("scale")->AsF64() == 1.25);
    CHECK(positions() != changed);
    REQUIRE(host.SaveModuleState(version, edited));
    CHECK(edited == clean);
    CHECK(info(offset).find("cells")->AsArray()->front().find("y")->AsF64() == raised);
    REQUIRE(command("preview_area 24") == "ok: area 24");
    CHECK(positions() == original);
}

void CheckFieldPatches(sim::GameHost& host) {
    using fixtures::ToBytes;
    const auto select = [&](std::vector<io::NamedBytes> files) {
        auto mount = io::MakeMemoryMount(std::move(files));
        REQUIRE(mount);
        io::Vfs pinned;
        pinned.Add(*mount);
        host.SetPackVfs(std::move(pinned));
        return host.ReloadMods({});
    };
    const auto inspect = [&](::core::StrView command) {
        ::core::Str reply;
        REQUIRE(host.ExecDevCommand(command, reply));
        const auto json = ::core::json::ParseText(reply);
        REQUIRE(json);
        return *json;
    };
    const auto height = [&] {
        return inspect("field_info 3702").find("cells")->AsArray()->front().find("y")->AsF64().value();
    };
    const auto yaw = [&] {
        return inspect("field_info 8000").find("models")->AsArray()->front().find("yaw")->AsF64().value();
    };
    const auto vertex = [&] {
        return inspect("field_geometry 0")
            .find("vertices")
            ->AsArray()
            ->front()
            .find("local")
            ->AsArray()
            ->front()
            .AsF64()
            .value();
    };
    const auto base_height = height();
    const auto base_yaw = yaw();
    const auto base_vertex = vertex();
    constexpr auto kBase = R"({"schema":1,"area":24,"edits":[{"x":102,"y":1,"z":18},
        {"id":0,"x":99.5,"y":3,"z":13,"yaw":90,"scale":1},{"id":0,"vertex":0,"local":[1,1,1]}]})";
    constexpr auto kOverlay = R"({"schema":1,"area":24,"edits":[{"id":0,"vertex":0,"local":[0.5,1,1]},
        {"x":102,"y":2,"z":18}]})";
    REQUIRE(select({{"mods/.pack_order", ToBytes("mods/base\nmods/art\n")},
                    {"mods/base/field/edits.json", ToBytes(kBase)},
                    {"mods/art/field/edits.json", ToBytes(kOverlay)}}));
    CHECK(height() == 2);
    CHECK(yaw() == 90);
    CHECK(vertex() == 0.5);
    u32 version{};
    std::vector<::core::byte> snapshot;
    REQUIRE(host.SaveModuleState(version, snapshot));
    ::core::Str reply;
    REQUIRE(host.ExecDevCommand("preview_area 9", reply));
    REQUIRE(host.RestoreModuleState(version, snapshot));
    CHECK(height() == 2);
    CHECK(vertex() == 0.5);
    for (const auto* invalid : {R"({"schema":1,"area":24,"edits":[{"id":0,"vertex":99999,"local":[1,1,1]}]})",
                                R"({"schema":1,"area":24,"edits":[{"x":102,"z":18,"y":1.1}]})",
                                R"({"schema":1,"area":24,"edits":[{"script":"field_camera reset"}]})",
                                R"({"schema":2,"area":24,"edits":[]})"}) {
        CHECK_FALSE(
            select({{"mods/.pack_order", ToBytes("mods/bad\n")}, {"mods/bad/field/edits.json", ToBytes(invalid)}}));
        CHECK(height() == 2);
        CHECK(yaw() == 90);
        CHECK(vertex() == 0.5);
    }
    REQUIRE(select({{"mods/.pack_order", {}}}));
    CHECK(height() == base_height);
    CHECK(yaw() == base_yaw);
    CHECK(vertex() == base_vertex);
    REQUIRE(host.RestoreModuleState(version, snapshot));
    CHECK(height() == base_height);
    CHECK(vertex() == base_vertex);
}

void CheckFieldControls(sim::GameHost& host, sim::HostBridge& bridge) {
    constexpr u32 kUp = sim::HostInputUp;
    constexpr u32 kRight = sim::HostInputRight;
    constexpr u32 kDown = sim::HostInputDown;
    constexpr u32 kLeft = sim::HostInputLeft;
    // Game_GetInput maps screen up to field north-west. Conflicting directions leave the spawn facing unchanged.
    constexpr std::array kPads{kUp, kUp | kRight, kRight, kRight | kDown, kDown, kDown | kLeft, kLeft, kLeft | kUp};
    ::core::Str result;
    // The camera anchor lies inside the crystal. The nearest open footprint clear of the foreman is on the walkway.
    constexpr ::core::f32 kWalkwayX = 102.0f;
    constexpr ::core::f32 kWalkwayY = 18.0f;
    constexpr u32 kWalkTicks = 24u;
    for (const auto* command : {"preview_area 24", "preview_area 24 10", "preview_area 24 0"}) {
        CAPTURE(command);
        for (u32 facing = 0u; facing < kPads.size(); ++facing) {
            CAPTURE(facing);
            REQUIRE(host.ExecDevCommand(command, result));
            REQUIRE(result.starts_with("ok:"));
            host.RenderExtract(0.0);
            CHECK(bridge.frame.position.x == kWalkwayX);
            CHECK(bridge.frame.position.y == kWalkwayY);
            bridge.input.held_mask = kPads[facing];
            host.Tick(1.0 / host.NativeTickHz());
            REQUIRE(host.QueryDomainJson("world", result));
            CHECK(result.contains(std::format(R"("facing":{})", facing)));
            for (u32 tick = 1u; tick < kWalkTicks; ++tick) host.Tick(1.0 / host.NativeTickHz());
            host.RenderExtract(0.0);
            CHECK((bridge.frame.position.x != kWalkwayX || bridge.frame.position.y != kWalkwayY));
        }
    }
    REQUIRE(host.ExecDevCommand("preview_area 24 0", result));
    bridge.input.held_mask = kUp | kLeft | kRight;
    host.Tick(1.0 / host.NativeTickHz());
    REQUIRE(host.QueryDomainJson("world", result));
    CHECK(result.contains(R"("leader":0)"));
    CHECK(result.contains(R"("facing":3)"));
    bridge.input = {};
    host.RenderExtract(0.0);
    const auto yaw = bridge.frame.camera.angles.z;
    bridge.input.look_x = -1.0f;
    for (u32 tick = 0; tick < 4u; ++tick) host.Tick(1.0 / host.NativeTickHz());
    host.RenderExtract(0.0);
    CHECK(bridge.frame.camera.angles.z < yaw);
    REQUIRE(host.QueryDomainJson("world", result));
    CHECK(result.contains(R"("leader":0)"));
    bridge.input.look_x = 0.0f;
    for (u32 tick = 0; tick < 6u; ++tick) host.Tick(1.0 / host.NativeTickHz());
    host.RenderExtract(0.0);
    CHECK(bridge.frame.camera.angles.z == doctest::Approx(yaw));
    bridge.input.pressed_mask = sim::HostInputPartyMenu;
    host.Tick(1.0 / host.NativeTickHz());
    host.RenderExtract(0.0);
    CHECK(bridge.frame.active_mode == "Camp");
    CHECK(bridge.frame.location == "area024");
    CHECK_FALSE(bridge.frame.world_meshes.empty());
    bridge.input = {};
}

void CheckPartyForms(sim::GameHost& host, sim::HostBridge& bridge) {
    constexpr std::array kNames{"Ryu", "Nina", "Ryu", "Whelp"};
    constexpr u32 kFirstForm = 7u;
    ::core::Str reply;
    for (u32 form = 0u; form < kNames.size(); ++form) {
        CAPTURE(form);
        REQUIRE(host.ExecDevCommand(std::format("preview_area 24 {}", kFirstForm + form), reply));
        REQUIRE(reply.starts_with("ok:"));
        bridge.frame.ui_commands.ClearBindings();
        host.RenderExtract(0.0);
        const auto& bindings = bridge.frame.ui_commands.bindings;
        const auto member = std::ranges::find(bindings, "party[0].name", &sim::UIBindingUpdate::key);
        REQUIRE(member != bindings.end());
        CHECK(member->text == kNames[form]);
    }
}

TEST_CASE("Modern module requires mounted content and preserves a field across failures and reload") {
    ::core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    sim::SimRuntime runtime;
    sim::GameHost host{runtime, &jobs};
    auto& bridge = runtime.Bridge();
    sim::BindBridgeVfs(bridge, vfs);
    CHECK_FALSE(host.LoadDynamic(TEST_MODERN_MODULE_PATH));
    REQUIRE_FALSE(host.IsLoaded());

    if (!MountTestDisc(vfs)) return;
    bridge.width = 1280;
    bridge.height = 720;
    REQUIRE(host.LoadDynamic(TEST_MODERN_MODULE_PATH));
    CHECK(host.ActiveGameId() == "bof3.modern");
    host.Tick(1.0 / host.NativeTickHz());
    host.RenderExtract(0.0);
    CHECK(bridge.frame.location == "area024");
    CHECK(bridge.frame.active_mode == "Field");
    CHECK(bridge.frame.Counter("area_id") == 24u);
    REQUIRE_FALSE(bridge.frame.world_meshes.empty());

    ::core::Str initial;
    ::core::Str current;
    REQUIRE(host.QueryDomainJson("world", current));
    CHECK(current.contains(R"("leader":10)"));
    CHECK(current.contains(R"("facing":3)"));
    CHECK(current.contains(R"("pos_x":99,"pos_y":12)"));
    REQUIRE(host.QueryDomainJson("oracle", initial));
    std::vector<::core::byte> snapshot;
    u32 version{};
    REQUIRE(host.SaveModuleState(version, snapshot));
    REQUIRE_FALSE(snapshot.empty());
    CHECK_FALSE(host.RestoreModuleState(version + 1u, snapshot));
    CHECK_FALSE(host.RestoreModuleState(version, ::core::ByteSpan{snapshot}.first(snapshot.size() - 1u)));
    ::core::Str reply;
    for (const auto* command : {"preview_area -1", "preview_area 9 trailing", "preview_area 65535", "preview_area 9 11",
                                "preview_area 24 1 2", "preview_area 9 -1"}) {
        CHECK(host.ExecDevCommand(command, reply));
        CHECK_FALSE(reply.starts_with("ok:"));
    }
    REQUIRE(host.QueryDomainJson("oracle", current));
    CHECK(current == initial);

    CheckFieldEditing(host, bridge);
    CheckFieldPatches(host);
    CheckFieldControls(host, bridge);
    CheckPartyForms(host, bridge);
    REQUIRE(host.ExecDevCommand("preview_area 9", reply));
    REQUIRE(host.QueryDomainJson("oracle", current));
    CHECK(current.contains("area009"));
    REQUIRE(host.RestoreModuleState(version, snapshot));
    REQUIRE(host.QueryDomainJson("oracle", current));
    CHECK(current == initial);
    REQUIRE(host.ReloadDynamic(TEST_MODERN_MODULE_PATH));
    REQUIRE(host.QueryDomainJson("oracle", current));
    CHECK(current == initial);
    CheckBattlePreview(host, bridge);
}
#endif

TEST_CASE("Script compatibility rules accept control callbacks and preserve signed damage") {
    sim::SimRuntime runtime;
    auto& rules = runtime.Rules();
    bof3::core::RegisterLuauRulePipelines(rules);
    constexpr ::core::StrID kDamage{"bof3.damage_limit"};
    REQUIRE(rules.find<sim::LuauRuleContext>(kDamage) != nullptr);
    sim::LuauHost vm{runtime};
    std::array<sim::ModScriptSet, 1u> mods{};
    mods.front().mod_id = "damage_policy";
    mods.front().control_luau = R"(
        rules.add("bof3.damage_limit", "signed", "after", 10, function(value, cancelled)
            return math.clamp(value, -42, 42), cancelled
        end)
    )";
    REQUIRE(vm.RunStage1Data(mods).has_value());
    REQUIRE(vm.RunStage2Control(mods).has_value());
    CHECK(bof3::core::EvaluateLuauRule(&rules, kDamage, -80.0).value == -42.0);
    CHECK(bof3::core::EvaluateLuauRule(&rules, kDamage, 80.0).value == 42.0);
    CHECK(bof3::core::EvaluateLuauRule(&rules, kDamage, 7.0).value == 7.0);
    // EvaluateArenaRule bridges to LuauRuleContext when no C++ ArenaRuleContext callback is registered.
    bof3::core::FrameArena arena{4096u};
    CHECK(bof3::core::EvaluateArenaRule(rules, arena, kDamage, 80.0).value == 42.0);
}

TEST_CASE("Cooked content round-trips header, catalog, images, animation shards, and FieldMap") {
    const auto hdr_b = EncodeCookedHeader(CookedContentHeader{.area_count = 3u, .enemy_anim_shard_count = 2u});
    const auto hdr = DecodeCookedHeader(hdr_b);
    CHECK((hdr.has_value() && hdr->schema == GameContent::kSchema && hdr->area_count == 3u &&
           hdr->enemy_anim_shard_count == 2u));
    CHECK_FALSE(DecodeCookedHeader(ByteSpan{hdr_b.data(), 4u}).has_value());

    GameContent src{};
    src.system_messages = {"", "Found {item}!", "{zenny} zenny"};
    src.items.push_back(Item{.name = "Herb", .id = 1u, .category = 0u, .price = 10, .pwr = 0, .def = 0, .agl = 0});
    src.abilities.push_back(Ability{.name = "Flare",
                                    .id = 7u,
                                    .cost = 6u,
                                    .power = 20u,
                                    .elements = 0u,
                                    .type = 0u,
                                    .flags = 0u,
                                    .ability_flags = 0u});
    src.stores.push_back(Shop{.slots = {{0u, 1u}, {1u, 3u}}});
    src.enemy_catalog.push_back(Enemy{
        .name = "Eye Goo", .id = 12u, .hp = 24, .pwr = 6, .def = 2, .agl = 4, .xp = 8, .money = 5, .sprite_id = 12u});
    src.area_manifest.push_back(AreaEntry{.area_id = "area024", .emi_path = "AREA024.EMI", .index = 24u});
    src.scores = {"bgm01"};
    src.score_media_ids = {11u};
    src.battle_packages = {"btl01"};
    src.battle_media_ids = {21u};
    src.xa_media_ids = {31u, 32u};
    GameContent dst{};
    REQUIRE(DecodeCookedCatalog(EncodeCookedCatalog(src), dst).has_value());
    CHECK((dst.system_messages == src.system_messages && dst.items.size() == 1u && dst.items[0].name == "Herb" &&
           dst.enemy_catalog[0].id == 12u && dst.score_media_ids == std::vector<u32>{11u} &&
           dst.battle_media_ids == std::vector<u32>{21u} && dst.xa_media_ids == std::vector<u32>{31u, 32u}));

    sim::RenderImage img{};
    img.width = 1u;
    img.height = 1u;
    img.rgba = {byte{255}, byte{128}, byte{64}, byte{255}};
    const auto img_out = DecodeRenderImageTable(EncodeRenderImageTable(std::vector<sim::RenderImage>{{}, img}, true));
    CHECK(
        (img_out.has_value() && img_out->size() == 2u && (*img_out)[0].width == 0u && (*img_out)[1].rgba == img.rgba));

    BattleAnimation anim{};
    anim.idle.frames.push_back(img);
    anim.idle.steps.push_back(BattleStep{.end_tick = 8u, .frame = 0u});
    const auto shards = EncodeBattleAnimationShards(std::vector<BattleAnimation>{{}, anim}, 1u);
    std::vector<BattleAnimation> da;
    REQUIRE((shards.size() == 1u && DecodeBattleAnimationShard(shards[0], da).has_value()));
    CHECK((da.size() == 2u && da[1].idle.steps.size() == 1u));

    FieldMap area{};
    area.area_id = "area024";
    area.display_name = "Dauna Mine";
    area.width = 2u;
    area.height = 1u;
    area.tiles = {0u, 0x10u};
    area.cell_codes = {0x01u, 0x21u};
    area.setup_lists = {{0x01u, 0xFFu}};
    area.corner_heights = {{0, 0, 0, 0}, {0.5f, 0.5f, 0.5f, 0.5f}};
    area.lifted_corner_heights = {{1, 1, 1, 1}, {1.5f, 1.5f, 1.5f, 1.5f}};
    area.cell_flags = {CellFlags::None, CellFlags::Blocked};
    area.grid = {1u, 2u};
    area.cell_patches.push_back(CellPatch{.x = 1u,
                                          .y = 0u,
                                          .gate = 0xFC01u,
                                          .grid = 3u,
                                          .code = 0u,
                                          .flags = CellFlags::None,
                                          .corners = {0.25f, 0.25f, 0.25f, 0.25f},
                                          .has_corners = true,
                                          .has_false_branch = true,
                                          .false_grid = 4u,
                                          .false_code = 0x10u,
                                          .false_flags = CellFlags::Blocked,
                                          .false_corners = {0.75f, 0.75f, 0.75f, 0.75f},
                                          .false_has_corners = true});
    area.animations.push_back(TileAnimation{.slot = 1u,
                                            .period = 4u,
                                            .frames = {{1u, 2u}, {3u, 3u}},
                                            .gate_kind = TileAnimGate::LookOrShop,
                                            .gate_flag = 0xFC01u});
    Placement npc{};
    npc.id = 9u;
    npc.talk_ref = 0x8000u;
    npc.script_program = {0x10u, 0x03u};
    area.placements.push_back(npc);
    const auto dec = DecodeFieldMap(EncodeFieldMap(area));
    REQUIRE(dec.has_value());
    CHECK((dec->cell_codes == area.cell_codes && dec->setup_lists == area.setup_lists &&
           dec->cell_patches[0].has_false_branch && dec->cell_patches[0].false_grid == 4u &&
           dec->cell_patches[0].false_code == 0x10u && dec->cell_patches[0].false_flags == CellFlags::Blocked &&
           dec->cell_patches[0].false_corners[0] == doctest::Approx(0.75f) &&
           dec->animations[0].gate_kind == TileAnimGate::LookOrShop && dec->animations[0].gate_flag == 0xFC01u &&
           dec->placements[0].talk_ref == 0x8000u &&
           dec->placements[0].script_program == std::vector<u8>{0x10u, 0x03u}));
}

TEST_CASE("CharacterStats, saturating math, LevelUp, Progression caps, and PersonalActionRules") {
    constexpr auto kMax = std::numeric_limits<i64>::max();
    constexpr auto kMin = std::numeric_limits<i64>::min();
    static_assert(SaturatingAdd(kMax, 1) == kMax && SaturatingAdd(kMin, -1) == kMin && SaturatingMul(kMax, 2) == kMax &&
                  SaturatingMul(kMin, -1) == kMax);
    CHECK((SaturatingAdd(kMax, kMax) == kMax && SaturatingAdd(kMin, kMin) == kMin && SaturatingAdd(kMax, kMin) == -1 &&
           SaturatingMul(kMax, -1) == -kMax && SaturatingMul(-2, kMin) == kMax && SaturatingMul(kMin, kMin) == kMax &&
           SaturatingMul(0, kMin) == 0 && SaturatingMul(-3, -7) == 21 && SaturatingMul(-3, 7) == -21));

    const CharacterStats wide{.hp = 5000,
                              .ap = 5000,
                              .strength = 5000,
                              .defense = 5000,
                              .agility = 5000,
                              .intelligence = 5000,
                              .level = 500,
                              .experience = 1'000'000};
    CHECK((CharacterStats{}.Valid() && StatCaps{}.Apply(wide).hp == 5000 && !StatCaps{.hp = -1}.Valid() &&
           !StatCaps{.experience = -1}.Valid()));
    const auto capped = StatCaps{.hp = 999, .strength = 999, .level = 99}.Apply(wide);
    CHECK((capped.hp == 999 && capped.strength == 999 && capped.level == 99 && capped.ap == 5000));
    const auto norm = StatCaps{.hp = 40,
                               .ap = 20,
                               .strength = 30,
                               .defense = 25,
                               .agility = 15,
                               .intelligence = 10,
                               .level = 5,
                               .experience = 200}
                          .Apply({.hp = -5,
                                  .ap = 100,
                                  .strength = 30,
                                  .defense = 26,
                                  .agility = 0,
                                  .intelligence = -1,
                                  .level = 0,
                                  .experience = 500});
    CHECK((norm.Valid() && norm.hp == 0 && norm.ap == 20 && norm.defense == 25 && norm.intelligence == 0 &&
           norm.level == 1 && norm.experience == 200));

    CharacterStats st{.hp = 100, .ap = 20, .strength = 10, .defense = 8, .agility = 12, .intelligence = 14, .level = 1};
    CHECK((AddExperience(st, -10) == 0 && AddExperience(st, 150) == 150 &&
           AddExperience(st, 100, {.experience = 200}) == 50 && AddExperience(st, 100, {.experience = 200}) == 0));
    CharacterStats near{.hp = kMax - 2, .experience = kMax - 5};
    CHECK((AddExperience(near, 100) == 5 && near.experience == kMax && ApplyGain(near, {.hp = 10}).hp == 2 &&
           ApplyGain(near, {.hp = -1}).hp == 0));
    const auto app = ApplyGain(st, {.hp = 100, .ap = 5, .strength = 5, .defense = 50, .agility = 1, .intelligence = 1},
                               {.hp = 150, .ap = 30, .strength = 15, .defense = 20, .agility = 12, .intelligence = 14});
    CHECK((app.hp == 50 && app.defense == 12 && app.agility == 0 && st.hp == 150 && st.defense == 20));
    CharacterStats lv{.hp = 40, .ap = 8, .strength = 5, .defense = 4, .agility = 6, .intelligence = 3};
    const StatGain gain{.hp = 7, .ap = 2, .strength = 1, .defense = 2, .agility = 1, .intelligence = 2};
    CHECK((LevelUp(lv, gain) && lv.level == 2 && lv.hp == 47 && !LevelUp(lv, gain, {.level = 2}) &&
           !LevelUp(lv, {.strength = -1})));
    CharacterStats max_lv{.level = kMax};
    CHECK_FALSE(LevelUp(max_lv, gain));

    // Progression caps.
    const Progression van{};
    const Progression wid{.hp_limit = 0, .ap_limit = 0, .stat_limit = 0};
    CHECK((van.Valid() && van.HpCap(999) == 999 && wid.HpCap(999) == 65535 &&
           Progression{.hp_limit = 5000, .ap_limit = 4000, .stat_limit = 3000}.StatCap(999) == 3000 &&
           !Progression{.hp_limit = 65536}.Valid() && Progression{.stat_limit = 65535}.Valid()));
    u16 v = 998;
    CHECK((van.AddCappedStat(v, 500, 999) == 1 && v == 999 && van.AddCappedStat(v, 1, 999) == 0));
    v = 60000;
    CHECK((wid.AddCappedStat(v, 10000, 999) == 1 && v == 65535));
    v = 100;
    CHECK((wid.AddCappedStat(v, -200, 999) == 1 && v == 0));
    v = 998;
    CHECK((van.AddStat(v, 2, 999) == 1 && v == 999));
    v = 5;
    CHECK((van.AddStat(v, -10, 999) == -5 && v == 0));
    v = 60000;
    CHECK((wid.AddStat(v, 10000, 999) == 5535 && v == 65535));
    CHECK((van.GainHp(900, 200, 999) == 999 && van.GainStat(5000, 0, 999) == 999 &&
           wid.GainStat(5000, 100, 999) == 5100 && van.ScaleStat(600, 200, 999) == 999 &&
           van.ScaleStat(-5, 100, 999) == 0 && wid.ScaleStat(600, 200, 999) == 1200 &&
           wid.ScaleStat(40000, 200, 999) == 65535 && van.ClampStat(1200, 999) == 999 &&
           wid.ClampStat(70000u, 999) == 65535));

    // Personal actions.
    const auto nc = PersonalActionRules::RouteProfile(CharacterForm::NinaChild);
    CHECK((nc.kind == FieldTurnKind::Turn && nc.facing_back == PersonalActionRules::kFacingUp &&
           nc.facing_away == PersonalActionRules::kFacingLeft && nc.finish == FieldTurnFinish::EndRoute &&
           PersonalActionRules::RouteProfile(CharacterForm::Peco).finish == FieldTurnFinish::LoopAnimation));
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuAdult, 3, PersonalActionRules::kScenarioMyriaStation,
                                              false, 3, false)
              .clear_mode);
    const auto sr = PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, true, 1, false);
    CHECK((sr.target_facing == PersonalActionRules::kFacingRight && sr.arrival_script == 0x50 &&
           PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, false).arrival_script == 0x52 &&
           PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, true).arrival_script == 0x40 &&
           PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, false, 1, false).arrival_script == 0x41));
    CHECK((PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 3, 3, 2, 1, 0x50).action ==
               PersonalActionRules::TurnAction::BeginScript &&
           PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 5, 5, 2, 1, 0x52).action ==
               PersonalActionRules::TurnAction::SelectScript &&
           PersonalActionRules::AdvanceRouteTurn(CharacterForm::Garr, 0, 3, 1, -1, 0).direction == 7));
    CHECK((PersonalActionRules::ActionProfile(CharacterForm::RyuChild).cue_scale == 10 &&
           PersonalActionRules::ActionProfile(CharacterForm::RyuAdult).adult_height_check &&
           PersonalActionRules::ActionProfile(CharacterForm::Teepo).windup_ticks == 8 &&
           PersonalActionRules::ActionProfile(CharacterForm::Peco).has_clearance_check));
    for (i32 c = 0; c < 256; ++c) {
        const bool deb = c == 0xF0 || c == 0xF1 || c == 0xF4;
        const bool tree = c == 0xF6 || c == 0xF7;
        PersonalActionRules::KickCellKind exp = PersonalActionRules::KickCellKind::None;
        if (deb) {
            exp = PersonalActionRules::KickCellKind::Debris;
        } else if (tree) {
            exp = PersonalActionRules::KickCellKind::BerryTree;
        }
        CHECK((PersonalActionRules::ClassifyKickCell(c) == exp &&
               PersonalActionRules::CellBlocksKick(c) == (deb || tree)));
    }
    for (u32 r = 0; r < 16; ++r) {
        PersonalActionRules::BerryOutcome exp = PersonalActionRules::BerryOutcome::Caterpillar;
        if (r < 7) {
            exp = PersonalActionRules::BerryOutcome::Berries;
        } else if (r < 12) {
            exp = PersonalActionRules::BerryOutcome::Empty;
        }
        CHECK(PersonalActionRules::KickBerryOutcome(r) == exp);
    }
    CHECK((!PersonalActionRules::KickDebrisBonus(5) && PersonalActionRules::KickDebrisBonus(6) &&
           PersonalActionRules::MakeSpawnParams(false).z_offset == 0x100 &&
           PersonalActionRules::MakeSpawnParams(true).link == 1));
}

TEST_CASE("bof3 save share format matches cross-engine BOF3S1, BOF3P1, and B3SV wire contract") {
    const ::core::SaveShareFormat fmt = ::core::SaveShareFormat::ForGameId("bof3.modern");
    CHECK(fmt.prefix == "BOF3S1:");
    CHECK(fmt.page_prefix == "BOF3P1:");
    CHECK(fmt.magic == std::array<char, 4u>{'B', '3', 'S', 'V'});
    std::vector<::core::byte> card(::core::kMemoryCardBytes);
    ::core::FormatBlankMemoryCard(card);
    const auto encoded = ::core::EncodeSaveString(::core::SaveShareKind::MemoryCard, card, fmt);
    REQUIRE(encoded.has_value());
    CHECK(encoded->starts_with("BOF3S1:"));
    const auto pages = ::core::SplitSaveStringForQr(*encoded, fmt);
    REQUIRE((pages && pages->size() == 1u && ::core::EncodeQrCode((*pages)[0u]).has_value()));
    const auto decoded = ::core::DecodeSaveString(*encoded, fmt);
    REQUIRE((decoded && decoded->kind == ::core::SaveShareKind::MemoryCard && decoded->raw_bytes == card));
}

} // namespace
