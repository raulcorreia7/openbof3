#include "../../src/world_map.hpp"
#include "../src/catalog.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <doctest/doctest.h>

namespace bof3 {
namespace {
using namespace engine::sim;

TEST_CASE("Regional overlays connect world map captions, guides and destinations") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;
    GameContent content;
    legacy::DiscCueReader disc;
    REQUIRE(disc.open(source));
    legacy::load_world_map(disc, content.world_map);
    const auto& regions = content.world_map.regions;
    REQUIRE(regions.size() == 11);
    usize captions = 0;
    usize guides = 0;
    std::array<bool, 17> fishing{};
    for (const auto& region : regions) {
        CAPTURE(region.area);
        REQUIRE_FALSE(region.marker.rgba.empty());
        for (const auto& stop : region.landmarks) {
            CAPTURE(stop.area);
            CHECK(stop.area < 200);
            CHECK(stop.caption.height == 16);
            CHECK(std::ranges::any_of(stop.caption.rgba, [](byte value) { return value != byte{}; }));
            if (stop.spot) {
                fishing.at(stop.spot - 1) = true;
                continue;
            }
            ++captions;
            if (stop.guide.empty()) continue;
            CHECK(stop.guide.size() == 15);
            CHECK(std::ranges::max(stop.guide) < 256);
            ++guides;
        }
    }
    CHECK(std::ranges::all_of(fishing, [](bool seen) { return seen; }));
    CHECK(captions == 73);
    CHECK(guides == 68);

    const auto& yraall = regions.front();
    REQUIRE(yraall.area == 16);
    REQUIRE(yraall.landmarks.size() == 12);
    const auto& cedar = yraall.landmarks[1];
    CHECK(cedar.area == 3);
    CHECK(cedar.caption.width == 72);
    REQUIRE_FALSE(cedar.guide.empty());
    CHECK(cedar.guide.front() == 5);
    const auto step = [&](usize dest, u32 key) {
        usize region = 0;
        usize spot = 0;
        return world_map_step(content, dest, key, region, spot);
    };
    usize region = 0;
    usize spot = 0;
    CHECK(world_map_step(content, 61, HostInputRight, region, spot) == 30);
    CHECK(spot == 1);
    CHECK(world_map_step(content, 30, HostInputRight, region, spot) == 30);
    CHECK(spot == 2);
    CHECK(world_map_step(content, 31, HostInputDown, region, spot) == 31);
    CHECK(spot == 0);
    CHECK(step(3, HostInputDown) == 3);
    CHECK(step(3, HostInputLeft) == 23);
    CHECK(step(3, HostInputRight) == 0);
    CHECK(step(3, HostInputNext) == 33);
    CHECK(step(16, HostInputPrevious) == 152);
    CHECK(step(152, HostInputNext) == 16);
    CHECK(step(200, HostInputRight) == 16);
}
} // namespace
} // namespace bof3
