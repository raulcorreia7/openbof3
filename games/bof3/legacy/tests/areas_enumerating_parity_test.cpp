#include <bof3/legacy/retail_adapter.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <doctest/doctest.h>
#include <iostream>

namespace {

using namespace bof3::legacy;
using engine::sim::AreaGridPayload;

TEST_CASE("Field catalog preserves the previous scene on load failure") {
    engine::sim::LoadAreas load = &engine_load_areas;
    std::vector<AreaGridPayload> areas(1);
    areas.front().area_id = "previous";
    Str error;
    CHECK_FALSE(load(nullptr, &areas, &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(load("missing-field-catalog.cue", &areas, &error));
    CHECK_FALSE(error.empty());
    REQUIRE(areas.size() == 1);
    CHECK(areas.front().area_id == "previous");
}

TEST_CASE("All USA field archives decode through the client adapter") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || *source == '\0') {
        std::cout << "[games_bof3_areas_enumerating_parity] BOF3_DISC unset; skipping disc area enumeration.\n";
        return;
    }

    std::vector<AreaGridPayload> areas;
    Str error;
    REQUIRE_MESSAGE(engine_load_areas(source, &areas, &error), error.c_str());
    REQUIRE(areas.size() == 200u);
    usize tiles = 0;
    usize cells = 0;
    usize traversable = 0;
    usize ground = 0;
    usize units = 0;
    usize formations = 0;
    for (const auto& area : areas) {
        CAPTURE(area.area_id);
        const usize count = usize{area.width} * area.height;
        REQUIRE(count > 0u);
        CHECK(area.tiles.size() == count);
        REQUIRE(area.grid.size() == count);
        CHECK(area.codes.size() == count);
        CHECK(area.corners.size() == count);
        CHECK(area.colors.size() == count);
        CHECK(area.atlas.size() == usize{area.atlas_width} * area.atlas_height * 4);
        CHECK(usize{std::ranges::max(area.grid)} < area.atlas.size() / (16 * 16 * 4));
        tiles += count;
        cells += area.decoded_cell_count;
        units += area.units.size();
        formations += area.formations.size();
        for (const auto& formation : area.formations) {
            REQUIRE_FALSE(formation.empty());
            CHECK(std::ranges::max(formation) < area.units.size());
        }
        const auto open = std::ranges::count(area.tiles, 0);
        if (open > 0) ++traversable;
        ground += static_cast<usize>(open);
    }

    std::cout << "[games_bof3_areas_enumerating_parity] maps=" << areas.size() << " cells=" << cells
              << " tiles=" << tiles << " traversable=" << traversable << " units=" << units << '\n';
    CHECK(tiles == 1263531u);
    CHECK(cells == 26219u);
    CHECK(formations == 544u);
    CHECK(ground == 275084u);
    CHECK(traversable == 191u);
    CHECK(units == 448u);

    const auto& first = areas.front();
    CHECK(first.area_id == "area000");
    CHECK(areas.back().area_id == "area199");
    REQUIRE(first.width == 100u);
    REQUIRE(first.height == 80u);
    CHECK(first.tiles.at(255) == 0);
    CHECK(first.tiles.at(336) == 1);
    CHECK(first.grid.at(336) == 223);
    constexpr std::array<i8, 4> slope{10, 8, 8, 8};
    CHECK(first.corners.at(336) == slope);
    // Area000, tile 223, bank 1, palette 4, U=16, V=0.
    const usize pixel = ((223 / 32) * first.atlas_width + 223 % 32) * 16 * 4;
    constexpr std::array<byte, 4> sample{byte{90}, byte{139}, byte{41}, byte{255}};
    for (usize i = 0; i < sample.size(); ++i) CHECK(first.atlas.at(pixel + i) == sample[i]);
    // Animated terrain in area104 depends on initial copies into two otherwise blank texture rows.
    const auto& animated = areas.at(104);
    CHECK(animated.atlas.at(22 * 16 * 4 + 1) == byte{41});
    CHECK(animated.atlas.at((animated.atlas_width + 20) * 16 * 4 + 1) == byte{74});
    const auto& enemies = areas.at(3).units;
    REQUIRE(enemies.size() == 6u);
    CHECK(enemies.at(3).name == "Eye Goo");
    CHECK(enemies.at(3).hp == 12);
    const std::vector<u32> first_formation{3, 3, 3};
    CHECK(areas.at(3).formations.at(0) == first_formation);

    std::vector<engine::sim::RenderImage> sprites;
    REQUIRE_MESSAGE(engine_load_sprites(source, &sprites, &error), error.c_str());
    REQUIRE(sprites.size() == 27);
    for (usize i = 0; i < 7; ++i) {
        const auto& image = sprites[i];
        REQUIRE(image.rgba.size() == usize{image.width} * image.height * 4);
        CHECK(std::ranges::contains(image.rgba, byte{255}));
        CHECK(image.rgba != sprites[i + 9].rgba);
        CHECK(sprites[i + 9].rgba != sprites[i + 18].rgba);
    }
    CHECK(std::ranges::contains(sprites.at(7).rgba, byte{255}));
    CHECK(std::ranges::contains(sprites.at(8).rgba, byte{255}));
    CHECK(sprites.at(7).rgba != sprites.at(8).rgba);
    CHECK(sprites.front().width == 24);
    CHECK(sprites.front().height == 40);
}

} // namespace
