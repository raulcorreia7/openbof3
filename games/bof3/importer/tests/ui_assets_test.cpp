#include <bof3/importer/retail_adapter.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/schema/ui_art.hpp>

#include "../../src/ui/canvas.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <doctest/doctest.h>
#include <memory>
#include <utility>

namespace bof3 {
namespace {

void CheckTitleArt(const std::vector<sim::RenderImage>& art) {
    const auto& sky = art[std::to_underlying(UIArt::Night)];
    CHECK(sky.width == 256);
    CHECK(sky.height == 88);
    const auto first = std::to_underlying(UIArt::Traveler);
    CHECK(art[first].rgba != art[first + 1].rgba);

    // Verify title screen sprites and pointing-hand cursor dimensions and palette fidelity.
    const auto check_art = [&](UIArt id, u32 width, u32 height) {
        const auto& img = art[std::to_underlying(id)];
        CHECK(img.width == width);
        CHECK(img.height == height);
        CHECK(std::ranges::any_of(img.rgba, [](byte value) { return value != byte{}; }));
    };
    check_art(UIArt::PressStart, 224u, 16u);
    check_art(UIArt::Trademark, 12u, 10u);
    check_art(UIArt::Copyright, 160u, 16u);
    check_art(UIArt::CopyrightLine2, 304u, 16u);
    check_art(UIArt::Cursor, 24u, 12u);
    check_art(UIArt::NewGame, 128u, 16u);
    check_art(UIArt::LoadGame, 144u, 16u);

    const auto& cursor_img = art[std::to_underlying(UIArt::Cursor)];
    u32 cursor_magenta = 0u;
    for (usize off = 0; off + 3u < cursor_img.rgba.size(); off += 4u) {
        const u32 r = std::to_integer<u32>(cursor_img.rgba[off + 0u]);
        const u32 g = std::to_integer<u32>(cursor_img.rgba[off + 1u]);
        const u32 b = std::to_integer<u32>(cursor_img.rgba[off + 2u]);
        if (r > 180u && g < 60u && b > 100u) ++cursor_magenta;
    }
    CHECK(cursor_magenta == 0u);
}

void CheckMenuChrome(const std::vector<sim::RenderImage>& art) {
    // Verify authentic retail menu chrome: ornate 9-slice frames, full-height tapestry strips,
    // 8x8 UI icons, style bevel colors, and zero-magenta window swatches.
    for (u32 i = 0; i < 4u; ++i) {
        const auto& corner = art[std::to_underlying(UIArt::FrameCorners) + i];
        CHECK(corner.width == 16u);
        CHECK(corner.height == 16u);
        const auto& edge = art[std::to_underlying(UIArt::FrameEdges) + i];
        CHECK(edge.width == 8u);
        CHECK(edge.height == 8u);
        const auto& strip = art[std::to_underlying(UIArt::MenuBackdrop) + i];
        CHECK(strip.width == 64u);
        CHECK(strip.height == 240u);
    }
    for (u32 i = 0; i < 16u; ++i) {
        const auto& icon = art[std::to_underlying(UIArt::Icons8) + i];
        CHECK(icon.width == 8u);
        CHECK(icon.height == 8u);
    }

    const auto& style_colors = art[std::to_underlying(UIArt::StyleColors)];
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
}

void CheckWindowSwatches(const std::vector<sim::RenderImage>& art) {
    const auto& win = art[std::to_underlying(UIArt::Window)];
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
}

void CheckMenuDrawing(const std::shared_ptr<GameContent>& content) {
    const auto& art = content->art;
    sim::HostBridge host;
    host.content = {GameContent::kSchema, content};
    host.width = 640;
    host.height = 360;
    const f32 ratio = static_cast<f32>(host.width) / static_cast<f32>(host.height);
    const Span<const sim::RenderImage> art_span(art.data(), art.size());
    DrawMenuBackdrop(host.frame, art_span, ratio, 9u);
    DrawWindowArt(host.frame, art_span, ratio, 0.10f, 0.10f, 0.50f, 0.40f, 10u, true);
    DrawGauge(host.frame, 0.14f, 0.20f, 0.24f, 0.016f, 0.65f, {0.20f, 0.85f, 0.35f, 1.0f}, 14u);
    DrawIcon8Art(host.frame, art_span, ratio, 1u, 0.14f, 0.26f, 0.03f, 15u);
    DrawPortraitArt(host.frame, art_span, ratio, 0u, 0.18f, 0.26f, 0.10f, 15u);
    CHECK_FALSE(host.frame.triangles.empty());
    CHECK(std::ranges::any_of(host.frame.quads, [](const auto& q) { return q.blend == sim::BlendMode::Additive; }));
    CHECK(std::ranges::any_of(host.frame.quads, [](const auto& q) { return q.blend == sim::BlendMode::Subtractive; }));
    CHECK(std::ranges::any_of(host.frame.images, [&](const auto& img) {
        return img.view.data() == art[std::to_underlying(UIArt::Icons8) + 1u].rgba.data();
    }));
    CHECK(std::ranges::any_of(host.frame.images, [&](const auto& img) {
        return img.view.data() == art[std::to_underlying(UIArt::Portraits)].rgba.data();
    }));
}

TEST_CASE("Disc artwork includes the mine props and activity animations") {
    const auto* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;

    auto content = std::make_shared<GameContent>();
    auto& art = content->art;
    Str error;
    REQUIRE_MESSAGE(engine_load_art(source, &art, &error), error);
    REQUIRE(art.size() == std::to_underlying(UIArt::Count));
    for (usize i = 0; i < art.size(); ++i) {
        CAPTURE(i);
        const auto& image = art[i];
        REQUIRE(image.rgba.size() == usize{image.width} * image.height * 4);
        CHECK(std::ranges::any_of(image.rgba, [](byte value) { return value != byte{}; }));
    }

    CheckTitleArt(art);
    CheckMenuChrome(art);
    CheckWindowSwatches(art);
    CheckMenuDrawing(content);
}
} // namespace
} // namespace bof3
