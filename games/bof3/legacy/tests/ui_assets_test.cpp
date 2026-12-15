#include <bof3/content.hpp>
#include <bof3/legacy/retail_adapter.hpp>

#include "../../src/ui_assets.hpp"

#include <algorithm>
#include <array>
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

    // Verify title screen sprites and pointing-hand cursor dimensions and palette fidelity.
    const auto check_art = [&](UiArt id, u32 width, u32 height) {
        const auto& img = art[std::to_underlying(id)];
        CHECK(img.width == width);
        CHECK(img.height == height);
        CHECK(std::ranges::any_of(img.rgba, [](byte value) { return value != byte{}; }));
    };
    check_art(UiArt::PressStart, 224u, 16u);
    check_art(UiArt::Trademark, 12u, 10u);
    check_art(UiArt::Copyright, 160u, 16u);
    check_art(UiArt::CopyrightLine2, 304u, 16u);
    check_art(UiArt::Cursor, 24u, 12u);
    check_art(UiArt::NewGame, 128u, 16u);
    check_art(UiArt::LoadGame, 144u, 16u);

    const auto& cursor_img = art[std::to_underlying(UiArt::Cursor)];
    u32 cursor_magenta = 0u;
    for (usize off = 0; off + 3u < cursor_img.rgba.size(); off += 4u) {
        const u32 r = std::to_integer<u32>(cursor_img.rgba[off + 0u]);
        const u32 g = std::to_integer<u32>(cursor_img.rgba[off + 1u]);
        const u32 b = std::to_integer<u32>(cursor_img.rgba[off + 2u]);
        if (r > 180u && g < 60u && b > 100u) ++cursor_magenta;
    }
    CHECK(cursor_magenta == 0u);

    // Verify authentic retail menu chrome: ornate 9-slice frames, full-height tapestry strips,
    // 8x8 UI icons, style bevel colors, and zero-magenta window swatches.
    for (u32 i = 0; i < 4u; ++i) {
        const auto& corner = art[std::to_underlying(UiArt::FrameCorners) + i];
        CHECK(corner.width == 16u);
        CHECK(corner.height == 16u);
        const auto& edge = art[std::to_underlying(UiArt::FrameEdges) + i];
        CHECK(edge.width == 8u);
        CHECK(edge.height == 8u);
        const auto& strip = art[std::to_underlying(UiArt::MenuBackdrop) + i];
        CHECK(strip.width == 64u);
        CHECK(strip.height == 240u);
    }
    for (u32 i = 0; i < 16u; ++i) {
        const auto& icon = art[std::to_underlying(UiArt::Icons8) + i];
        CHECK(icon.width == 8u);
        CHECK(icon.height == 8u);
    }

    const auto& style_colors = art[std::to_underlying(UiArt::StyleColors)];
    REQUIRE(style_colors.width == 5u);
    REQUIRE(style_colors.height == 1u);
    for (u32 s = 0; s < 5u; ++s) {
        const u32 r = std::to_integer<u32>(style_colors.rgba[usize{s} * 4u + 0u]);
        const u32 g = std::to_integer<u32>(style_colors.rgba[usize{s} * 4u + 1u]);
        const u32 b = std::to_integer<u32>(style_colors.rgba[usize{s} * 4u + 2u]);
        const u32 a = std::to_integer<u32>(style_colors.rgba[usize{s} * 4u + 3u]);
        CHECK(a == 255u);
        CHECK(std::max({r, g, b}) >= 32u);
    }
    CHECK(std::to_integer<u32>(style_colors.rgba[1u * 4u + 2u]) >
          std::to_integer<u32>(style_colors.rgba[1u * 4u + 0u]));
    CHECK(std::to_integer<u32>(style_colors.rgba[2u * 4u + 1u]) >
          std::to_integer<u32>(style_colors.rgba[2u * 4u + 0u]));

    const auto& win = art[std::to_underlying(UiArt::Window)];
    REQUIRE(win.width == 80u);
    REQUIRE(win.height == 16u);
    std::array<u32, 5> avg_r{};
    std::array<u32, 5> avg_g{};
    std::array<u32, 5> avg_b{};
    for (u32 s = 0; s < 5u; ++s) {
        u32 sr = 0u;
        u32 sg = 0u;
        u32 sb = 0u;
        u32 magenta = 0u;
        for (u32 y = 0; y < 16u; ++y) {
            for (u32 x = 0; x < 16u; ++x) {
                const usize off = (usize{y} * win.width + s * 16u + x) * 4u;
                const u32 r = std::to_integer<u32>(win.rgba[off + 0u]);
                const u32 g = std::to_integer<u32>(win.rgba[off + 1u]);
                const u32 b = std::to_integer<u32>(win.rgba[off + 2u]);
                sr += r;
                sg += g;
                sb += b;
                if (r > 180u && g < 80u && b > 160u) ++magenta;
            }
        }
        avg_r[s] = sr / 256u;
        avg_g[s] = sg / 256u;
        avg_b[s] = sb / 256u;
        CHECK(magenta == 0u);
        CHECK(std::max({avg_r[s], avg_g[s], avg_b[s]}) >= 30u);
    }
    CHECK(avg_g[2] > avg_r[2]);
    CHECK(avg_g[2] > avg_b[2]);
    CHECK(avg_r[3] > avg_b[3]);

    // Verify rendering helpers emit ornate 9-slice frames, additive/subtractive bevels, backdrop,
    // gauges, 8x8 icons, and portraits cleanly.
    host.frame = {};
    draw_menu_backdrop(host, 9u);
    draw_window(host, 0.10f, 0.10f, 0.50f, 0.40f, true);
    draw_gauge(host.frame, 0.14f, 0.20f, 0.24f, 0.016f, 0.65f, {0.20f, 0.85f, 0.35f, 1.0f}, 14u);
    draw_icon8_art(host.frame, art, 16.0f / 9.0f, 1u, 0.14f, 0.26f, 0.03f, 15u);
    draw_portrait_art(host.frame, art, 16.0f / 9.0f, 0u, 0.18f, 0.26f, 0.10f, 15u);
    CHECK_FALSE(host.frame.triangles.empty());
    CHECK(std::ranges::any_of(host.frame.quads,
                              [](const auto& q) { return q.blend == engine::sim::BlendMode::Additive; }));
    CHECK(std::ranges::any_of(host.frame.quads,
                              [](const auto& q) { return q.blend == engine::sim::BlendMode::Subtractive; }));
    CHECK(std::ranges::any_of(host.frame.images, [&](const auto& img) {
        return img.view.data() == art[std::to_underlying(UiArt::Icons8) + 1u].rgba.data();
    }));
    CHECK(std::ranges::any_of(host.frame.images, [&](const auto& img) {
        return img.view.data() == art[std::to_underlying(UiArt::Portraits)].rgba.data();
    }));
}
} // namespace
} // namespace bof3
