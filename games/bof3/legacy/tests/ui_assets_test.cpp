#include <bof3/content.hpp>
#include <bof3/legacy/retail_adapter.hpp>

#include "../../src/ui_assets.hpp"

#include <algorithm>
#include <cstdlib>
#include <doctest/doctest.h>
#include <memory>
#include <utility>

namespace bof3 {
namespace {

TEST_CASE("Disc artwork includes the mine props and activity animations") {
    const auto* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;

    auto content = std::make_shared<GameContent>();
    auto& art = content->art;
    Str error;
    REQUIRE_MESSAGE(engine_load_art(source, &art, &error), error);
    REQUIRE(art.size() == std::to_underlying(UiArt::Count));
    for (usize i = 0; i < art.size(); ++i) {
        CAPTURE(i);
        const auto& image = art[i];
        REQUIRE(image.rgba.size() == usize{image.width} * image.height * 4);
        CHECK(std::ranges::any_of(image.rgba, [](byte value) { return value != byte{}; }));
    }

    engine::sim::HostBridge host;
    host.content = {GameContent::schema, content};
    host.width = 640;
    host.height = 360;
    draw_chrysm(host, .5f, .55f, .37f, 5);
    draw_car(host, .5f, .61f, .25f, 5);
    draw_cage(host, .5f, .55f, .24f, 7);
    REQUIRE(host.frame.images.size() == 3);
    const auto& cage = host.frame.images.back();
    CHECK(cage.x + cage.w * .5f == doctest::Approx(.5f));
    CHECK(cage.y + cage.h == doctest::Approx(.55f));
    REQUIRE(cage.width == 160);
    REQUIRE(cage.height == 176);
    // The whelp must remain visible through the gaps between solid bars.
    usize opaque = 0;
    for (usize x = 0; x < cage.width; ++x)
        if (cage.view[(100 * cage.width + x) * 4 + 3] != byte{}) ++opaque;
    CHECK(opaque > 0);
    CHECK(opaque < cage.width);
    const auto& sky = art[std::to_underlying(UiArt::Night)];
    CHECK(sky.width == 256);
    CHECK(sky.height == 88);
    const auto first = std::to_underlying(UiArt::Traveler);
    for (u32 tick = 0; tick <= 6; ++tick) {
        CAPTURE(tick);
        host.frame = {};
        draw_activity_background(host, "desert", tick, .09f, .445f, .82f, .215f);
        REQUIRE_FALSE(host.frame.images.empty());
        CHECK(host.frame.images.front().view.data() == sky.rgba.data());
        CHECK(host.frame.images.back().view.data() == art[first + tick % 6].rgba.data());
    }
    CHECK(art[first].rgba != art[first + 1].rgba);
    for (u32 turns = 0; turns <= 4; ++turns) {
        CAPTURE(turns);
        host.frame = {};
        draw_activity_background(host, "well", turns, .09f, .445f, .82f, .215f);
        REQUIRE_FALSE(host.frame.images.empty());
        const auto& pose = host.frame.images.back();
        CHECK(pose.view.data() == art[std::to_underlying(UiArt::Well) + turns].rgba.data());
        CHECK(pose.x + pose.w == doctest::Approx(.50f));
    }
}
} // namespace
} // namespace bof3
