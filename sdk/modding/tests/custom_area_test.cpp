#include <engine/sim/world.hpp>
#include <openbof/modding/custom_area.hpp>
#include <openbof/modding/mod_loader.hpp>

#include <doctest/doctest.h>
#include <limits>

using namespace openbof;
using namespace openbof::modding;

TEST_CASE(
    "sdk::modding custom_area extracts regions, heights, ledges, ladders, entities, and triggers from data.luau") {
    sim::SimWorld world;
    TwoStageModLoader loader(world);

    ModPackage pkg{};
    pkg.manifest.id = "mod.custom_area_test";
    pkg.manifest.version = {1, 0, 0};
    pkg.manifest.sdk_api_version = {1, 0, 0};
    pkg.manifest.kind = openbof::PackKind::Mod;
    pkg.data_luau = R"luau(
data.extend({
    {
        type = "custom_area",
        id = "custom_courtyard",
        name = "Cedar Courtyard",
        atlas_source = "area002",
        width = 24,
        height = 20,
        spawn_x = 12.5,
        spawn_y = 10.5,
        wall_border = true,
        safe_zone = true,
        all_items_shop = true,
        floor_tile_x = 38,
        floor_tile_y = 28,
    },
    {
        type = "custom_area_region",
        id = "custom_courtyard.terrace",
        area = "custom_courtyard",
        order = 1,
        x = 3, y = 6, w = 4, h = 4,
        height = 0.75,
        cell_code = 0x00,
    },
    {
        type = "custom_area_region",
        id = "custom_courtyard.ledge_top",
        area = "custom_courtyard",
        order = 2,
        x = 4, y = 6, w = 2, h = 1,
        height = 0.75,
        cell_code = 0x70,
    },
    {
        type = "custom_area_region",
        id = "custom_courtyard.ledge_bot",
        area = "custom_courtyard",
        order = 3,
        x = 4, y = 5, w = 2, h = 1,
        height = 0.0,
        cell_code = 0x70,
    },
    {
        type = "custom_area_region",
        id = "custom_courtyard.ladder",
        area = "custom_courtyard",
        order = 4,
        x = 7, y = 7, w = 1, h = 1,
        height = 0.375,
        cell_code = 0xB3,
    },
    {
        type = "custom_area_region",
        id = "custom_courtyard.ramp",
        area = "custom_courtyard",
        order = 5,
        x = 3, y = 10, w = 2, h = 4,
        ramp_dir = "north",
        height_start = 0.0,
        height_end = 0.75,
    },
    {
        type = "custom_area_entity",
        id = "custom_courtyard.portal_retail",
        area = "custom_courtyard",
        kind = "portal",
        x = 12.5, y = 3.5,
        label = "To Area 000",
        target_area = "area000",
        target_x = 10.5, target_y = 10.5,
    },
    {
        type = "custom_area_entity",
        id = "custom_courtyard.chapter_0",
        area = "custom_courtyard",
        kind = "chapter_portal",
        x = 6.5, y = 3.5,
        label = "SCENA00",
        target_chapter = 0,
    },
    {
        type = "custom_area_entity",
        id = "custom_courtyard.boss",
        area = "custom_courtyard",
        kind = "boss_spawner",
        x = 18.5, y = 10.5,
        label = "Wildcard Boss",
        spawner_mode = "wildcard_boss",
    },
    {
        type = "custom_area_trigger",
        id = "custom_courtyard.terrace_trig",
        area = "custom_courtyard",
        x = 4.0, y = 7.0, w = 2.0, h = 2.0,
        once = false,
        banner = "Entered Terrace",
        event = "custom_courtyard.terrace",
        payload = 42,
    },
})
)luau";

    auto report = loader.LoadAll({std::move(pkg)});
    REQUIRE(report.has_value());

    auto from_db = ExtractCustomAreas(loader.Luau().Prototypes());
    REQUIRE(from_db.has_value());
    REQUIRE(from_db->size() == 1u);

    const CustomAreaSpec& area = from_db->front();
    CHECK(area.id == "custom_courtyard");
    CHECK(area.name == "Cedar Courtyard");
    CHECK(area.atlas_source == "area002");
    CHECK(area.width == 24u);
    CHECK(area.height == 20u);
    CHECK(area.default_floor.use_coords);
    CHECK(area.default_floor.x == 38u);
    CHECK(area.default_floor.y == 28u);
    CHECK(area.all_items_shop);
    REQUIRE(area.regions.size() == 5u);
    CHECK(area.regions[0].id == "custom_courtyard.terrace");
    CHECK(area.regions[1].cell_code == Opt<u8>{0x70u});
    CHECK(area.regions[3].cell_code == Opt<u8>{0xB3u});
    CHECK(area.regions[4].ramp_dir == CustomRampDir::North);
    CHECK(area.entities.size() == 3u);
    REQUIRE(area.triggers.size() == 1u);
    CHECK(area.triggers.front().event_name == "custom_courtyard.terrace");
    CHECK(area.triggers.front().payload == doctest::Approx(42.0));

    // PrototypeRegistry round-trip must also succeed cleanly.
    auto from_reg = ExtractCustomAreas(loader.Prototypes());
    REQUIRE(from_reg.has_value());
    REQUIRE(from_reg->size() == 1u);
    CHECK(from_reg->front().id == "custom_courtyard");
}

TEST_CASE("sdk::modding custom_area validates bounds and rejects malformed specs") {
    sim::PrototypeDb db;
    sim::PrototypeRecord area{};
    area.category = "custom_area";
    area.id = "bad_area";
    area.numbers["width"] = 8;
    area.numbers["height"] = 8;
    area.numbers["spawn_x"] = 20; // Out of bounds!
    area.numbers["spawn_y"] = 4;
    db.Upsert(area);

    sim::PrototypeRecord portal{};
    portal.category = "custom_area_entity";
    portal.id = "bad_portal";
    portal.strings["area"] = "bad_area";
    portal.strings["kind"] = "portal";
    portal.numbers["x"] = 4;
    portal.numbers["y"] = 4;
    // Missing target_area!
    db.Upsert(portal);

    auto res = ExtractCustomAreas(db);
    CHECK_FALSE(res.has_value());
    CHECK(res.error().size() >= 2u);
}

TEST_CASE("sdk::modding compute_ramp_corners generates continuous monotonic heights") {
    const auto bottom = ComputeRampCorners(CustomRampDir::North, 0, 3, 1, 4, 0.0f, 0.75f);
    const auto top = ComputeRampCorners(CustomRampDir::North, 0, 0, 1, 4, 0.0f, 0.75f);
    CHECK(bottom[2] == doctest::Approx(0.0f));
    CHECK(bottom[0] == doctest::Approx(0.1875f));
    CHECK(top[0] == doctest::Approx(0.75f));
    CHECK(top[2] == doctest::Approx(0.5625f));
}

TEST_CASE("sdk::modding custom_area allows large dimensions and rejects zero or overflowing specs") {
    CustomAreaSpec large_sq{};
    large_sq.id = "large_sq";
    large_sq.width = 512u;
    large_sq.height = 512u;
    large_sq.spawn = {256.0f, 256.0f};
    CHECK(ValidateCustomArea(large_sq).empty());

    CustomAreaSpec large_rect{};
    large_rect.id = "large_rect";
    large_rect.width = 1024u;
    large_rect.height = 512u;
    large_rect.spawn = {512.0f, 256.0f};
    CustomAreaRegion east_hall{};
    east_hall.id = "east_hall";
    east_hall.x = 900u;
    east_hall.y = 400u;
    east_hall.w = 124u;
    east_hall.h = 112u;
    large_rect.regions.push_back(east_hall);
    CHECK(ValidateCustomArea(large_rect).empty());

    CustomAreaSpec zero_w = large_sq;
    zero_w.id = "zero_w";
    zero_w.width = 0u;
    CHECK_FALSE(ValidateCustomArea(zero_w).empty());

    CustomAreaSpec zero_h = large_sq;
    zero_h.id = "zero_h";
    zero_h.height = 0u;
    CHECK_FALSE(ValidateCustomArea(zero_h).empty());

    CustomAreaSpec overflow_dims = large_sq;
    overflow_dims.id = "overflow_dims";
    overflow_dims.width = 100000u;
    overflow_dims.height = 100000u;
    CHECK_FALSE(ValidateCustomArea(overflow_dims).empty());

    CustomAreaSpec overflow_region = large_sq;
    overflow_region.id = "overflow_region";
    CustomAreaRegion bad_span{};
    bad_span.id = "bad_span";
    bad_span.x = 10u;
    bad_span.y = 10u;
    bad_span.w = std::numeric_limits<u32>::max();
    bad_span.h = 1u;
    overflow_region.regions.push_back(bad_span);
    CHECK_FALSE(ValidateCustomArea(overflow_region).empty());
}
