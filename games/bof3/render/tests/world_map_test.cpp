#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/render/scene/world_map_render.hpp>
#include <bof3/systems/world/map_controller.hpp>
#include <bof3/systems/world/region_registry.hpp>

// clang-format off
#include <bof3/systems/core/game_rand.hpp>
// clang-format on

#include <cstdlib>
#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::world;

FieldMap MakeTestRegionalMap(u32 width, u32 height) {
    FieldMap map{};
    map.width = width;
    map.height = height;
    const usize cells = static_cast<usize>(width) * height;
    map.corner_heights.assign(cells, {0.2f, 0.2f, 0.2f, 0.2f});
    map.cell_flags.assign(cells, CellFlags::None);
    // Mark a blocked mountain tile at (10, 10)
    if (width > 10u && height > 10u) {
        map.cell_flags[10u * width + 10u] = CellFlags::Blocked;
    }
    return map;
}

TEST_CASE("Regional registry covers all 5 world folders (world00..04) and 11 retail overlays") {
    const auto all = AllRegionalWorlds();
    REQUIRE(all.size() == kRegionalMapCount);

    for (u8 w = 0u; w < kWorldFolderCount; ++w) {
        const auto in_world = RegionsInWorldFolder(w);
        CHECK_FALSE(in_world.empty());
    }

    CHECK(ResolveRegionalEmiPath(16u) == "bin/world00/area016.emi");
    CHECK(ResolveRegionalEmiPath(45u) == "bin/world01/area045.emi");
    CHECK(ResolveRegionalEmiPath(104u) == "bin/world02/area104.emi");
    CHECK(ResolveRegionalEmiPath(121u) == "bin/world03/area121.emi");
    CHECK(ResolveRegionalEmiPath(152u) == "bin/world04/area152.emi");

    const auto* sea = FindRegionalWorldByArea(104u);
    REQUIRE(sea != nullptr);
    CHECK(sea->is_sea_crossing);
    CHECK(sea->default_vehicle == WorldVehicle::BlackShip);

    const auto* desert = FindRegionalWorldByArea(152u);
    REQUIRE(desert != nullptr);
    CHECK(desert->is_desert);
    CHECK(desert->allows_camp);
}

TEST_CASE("WorldMapController handles FieldMap traversal, ? encounters, camp, sea crossing, and rendering") {
    FieldMap map = MakeTestRegionalMap(32u, 32u);
    WorldMapContent content{};
    WorldMapContent::Region reg{};
    reg.area = 16u;
    reg.landmarks.push_back({3u, {}, {5u, 6u, 7u}, 0u, {12.0f, 12.0f}});
    reg.landmarks.push_back({30u, {}, {}, 2u, {18.0f, 12.0f}});
    content.regions.push_back(std::move(reg));

    WorldMapController wm{};
    sim::EventBus bus{};
    REQUIRE(wm.EnterRegion(16u, &map, &content, 0u, &bus));
    CHECK(wm.IsActive());
    CHECK(wm.ActiveWorldFolder() == 0u);
    CHECK(wm.Nodes().size() == 2u);

    // Blocked mountain cell is impassable on foot, passable by air
    CHECK_FALSE(wm.IsTilePassable({10.5f, 10.5f}, WorldVehicle::Walk));
    CHECK(wm.IsTilePassable({10.5f, 10.5f}, WorldVehicle::Air));

    // Confirm on regular landmark enters location
    wm.SetPosition({12.0f, 12.0f});
    const auto enter_loc = wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016, nullptr, &bus);
    CHECK(enter_loc.action == WorldMapAction::EnterLocation);
    CHECK(enter_loc.target_area == 3u);

    // Confirm on fishing landmark enters fishing spot
    wm.SetPosition({18.0f, 12.0f});
    const auto enter_fish = wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016, nullptr, &bus);
    CHECK(enter_fish.action == WorldMapAction::EnterFishingSpot);
    CHECK(enter_fish.fishing_spot == 2u);

    // Fairy Village node & Outer Sea port node
    wm.RegisterFairyNode(175u, {22.0f, 12.0f});
    wm.SetPosition({22.0f, 12.0f});
    CHECK(wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016).action == WorldMapAction::EnterFairyVillage);

    wm.RegisterSeaPortNode(104u, {26.0f, 12.0f});
    wm.SetPosition({26.0f, 12.0f});
    const auto sea_cross = wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016);
    CHECK(sea_cross.action == WorldMapAction::CrossOuterSea);
    CHECK(sea_cross.target_area == 104u);

    // Camp trigger
    CHECK(wm.Step({.pressed_mask = sdk::kInputMenu}, 0.016, nullptr, &bus).action == WorldMapAction::EnterCamp);

    // "?" random encounter pops up then triggers on Confirm or forced step distance
    bof3::core::GameRand rng{0x1234u};
    wm.SetPosition({2.0f, 2.0f});
    bool saw_question = false;
    bool triggered = false;
    for (u32 i = 0u; i < 40u && !triggered; ++i) {
        const auto res = wm.Step({.move_x = 1.0f, .encounter_rate_scale = 1.5f}, 0.1, &rng, &bus);
        if (wm.ActiveQuestionMark().active) saw_question = true;
        if (res.action == WorldMapAction::StartQuestionEncounter) triggered = true;
    }
    CHECK(saw_question);
    CHECK(triggered);

    // Render uses AreaPresenter + PsxPrimEmitter from FieldMap (zero synthetic sin*cos)
    field::AreaPresenter presenter{};
    story::PsxPrimEmitter emitter{};
    const auto stats = world::RenderWorldMap(wm, presenter, emitter);
    CHECK(stats.terrain_stats.terrain_quads == 32u * 32u);
    CHECK(stats.pin_sprites == wm.Nodes().size());
    CHECK(stats.route_dot_sprites > 0u);
    CHECK(emitter.PrimitiveCount() ==
          stats.route_dot_sprites + stats.pin_sprites + 1u + (stats.question_mark_drawn ? 1u : 0u));
}

TEST_CASE("Desert camp and Outer Sea crossing rules") {
    FieldMap desert_map = MakeTestRegionalMap(24u, 24u);
    WorldMapController wm{};
    REQUIRE(wm.EnterRegion(152u, &desert_map, nullptr));
    CHECK(wm.ActiveWorldFolder() == 4u);

    const auto camp = wm.Step({.pressed_mask = sdk::kInputMenu, .desert_event_active = true}, 0.016);
    CHECK(camp.action == WorldMapAction::EnterDesertCamp);
    CHECK(camp.desert_event_camp);

    FieldMap sea_map = MakeTestRegionalMap(24u, 24u);
    REQUIRE(wm.EnterRegion(104u, &sea_map, nullptr));
    CHECK(wm.Vehicle() == WorldVehicle::BlackShip);
    // Cannot camp on ship in Outer Sea
    CHECK(wm.Step({.pressed_mask = sdk::kInputMenu}, 0.016).action == WorldMapAction::None);
}

TEST_CASE("RenderWorldMap retains static terrain geometry across steady-state frames and rebuilds on change") {
    constexpr u32 kWorldW = 96u;
    constexpr u32 kWorldH = 96u;
    FieldMap big_map = MakeTestRegionalMap(kWorldW, kWorldH);
    WorldMapController wm{};
    REQUIRE(wm.EnterRegion(16u, &big_map, nullptr));

    field::AreaPresenter presenter{};
    story::PsxPrimEmitter emitter{};
    const field::AreaPresentOptions opts{
        .frame_count = 1u, .aspect_ratio = 16.0f / 9.0f, .allow_widescreen = true, .atlas_texture_id = 0x100010ULL};

    const auto s1 = world::RenderWorldMap(wm, presenter, emitter, opts);
    REQUIRE(s1.terrain_stats.terrain_quads == usize{kWorldW} * kWorldH);
    const auto* verts_ptr_1 = presenter.LastVertices().data();
    const usize verts_size_1 = presenter.LastVertices().size();
    REQUIRE(verts_ptr_1 != nullptr);
    REQUIRE(verts_size_1 > 0u);

    // Move leader and advance frame_count: static terrain geometry is retained without rebuilding.
    wm.SetPosition({12.0f, 14.0f});
    const auto s2 = world::RenderWorldMap(
        wm, presenter, emitter,
        {.frame_count = 42u, .aspect_ratio = 16.0f / 9.0f, .allow_widescreen = true, .atlas_texture_id = 0x100010ULL});
    CHECK(s2.terrain_stats.terrain_quads == usize{kWorldW} * kWorldH);
    CHECK(presenter.LastVertices().data() == verts_ptr_1);
    CHECK(presenter.LastVertices().size() == verts_size_1);
    CHECK(emitter.PrimitiveCount() == 1u);

    // Changing atlas texture ID triggers a rebuild cleanly.
    const auto s3 = world::RenderWorldMap(
        wm, presenter, emitter,
        {.frame_count = 43u, .aspect_ratio = 16.0f / 9.0f, .allow_widescreen = true, .atlas_texture_id = 0x100011ULL});
    CHECK(s3.terrain_stats.terrain_quads == usize{kWorldW} * kWorldH);
    REQUIRE(!presenter.LastMeshDraws().empty());
    CHECK(presenter.LastMeshDraws().front().texture_id == 0x100011ULL);

    // Switching to a different regional area with different dimensions rebuilds terrain cleanly.
    FieldMap small_map = MakeTestRegionalMap(16u, 16u);
    REQUIRE(wm.EnterRegion(45u, &small_map, nullptr));
    const auto s4 = world::RenderWorldMap(wm, presenter, emitter, opts);
    CHECK(s4.terrain_stats.terrain_quads == 16u * 16u);
    CHECK(presenter.LastVertices().size() < verts_size_1);
}

TEST_CASE("Real-disc all 5 regional worlds (world00..04) load FieldMap geometry and render") {
    const char* source = std::getenv("BOF3_DISC");
    if (source == nullptr || source[0] == '\0') return;

    sim::ContentPackage pkg{};
    ::core::Str content_err{};
    REQUIRE_MESSAGE(engine_load_content(source, &pkg, &content_err), content_err);
    const auto content = std::static_pointer_cast<const bof3::GameContent>(pkg.data);
    REQUIRE(content != nullptr);
    REQUIRE(content->world_map.regions.size() == kRegionalMapCount);

    std::array<bool, kWorldFolderCount> worlds_verified{};
    field::AreaPresenter presenter{};
    story::PsxPrimEmitter emitter{};

    for (const auto& spec : AllRegionalWorlds()) {
        CAPTURE(spec.area_id);
        CAPTURE(spec.world_index);
        FieldMap area{};
        ::core::Str error{};
        REQUIRE_MESSAGE(engine_load_area(source, spec.area_id, &area, &error), error);
        CHECK(area.width > 0u);
        CHECK(area.height > 0u);
        CHECK_FALSE(area.corner_heights.empty());

        WorldMapController wm{};
        REQUIRE(wm.EnterRegion(spec.area_id, &area, &content->world_map));
        const auto render_stats = world::RenderWorldMap(wm, presenter, emitter);
        CHECK(render_stats.terrain_stats.terrain_quads == static_cast<usize>(area.width) * area.height);
        CHECK(emitter.PrimitiveCount() == render_stats.route_dot_sprites + render_stats.pin_sprites + 1u +
                                              (render_stats.question_mark_drawn ? 1u : 0u));
        worlds_verified[spec.world_index] = true;
    }

    for (u8 w = 0u; w < kWorldFolderCount; ++w) {
        CAPTURE(w);
        CHECK(worlds_verified[w]);
    }
}

} // namespace
