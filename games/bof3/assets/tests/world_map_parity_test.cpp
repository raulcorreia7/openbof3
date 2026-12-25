#include <bof3/assets/import/catalog.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <doctest/doctest.h>

namespace bof3 {
namespace {
using namespace sim;

TEST_CASE("Regional overlays connect world map captions, guides and destinations") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;
    GameContent content;
    assets::import::DiscCueReader disc;
    REQUIRE(disc.Open(source));
    assets::import::LoadWorldMap(disc, content.world_map);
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
}
} // namespace
} // namespace bof3
