#include <engine/client/font_hq.hpp>

#include <array>
#include <cstddef>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client;

[[nodiscard]] std::vector<std::byte> to_bytes(Span<const u8> src) {
    std::vector<std::byte> out;
    out.reserve(src.size());
    for (const u8 b : src) {
        out.push_back(static_cast<std::byte>(b));
    }
    return out;
}

TEST_CASE("font_hq: scale2x doubles solid and smooths diagonal alpha glyphs") {
    const std::array<u8, 4> solid{255u, 255u, 255u, 255u};
    const GlyphImageAlpha out_solid = upscale_glyph_scale2x_alpha(solid, 2u, 2u);
    REQUIRE(out_solid.width == 4u);
    REQUIRE(out_solid.height == 4u);
    CHECK(out_solid.pixels.size() == 16u);
    for (const u8 px : out_solid.pixels) {
        CHECK(px == 255u);
    }

    // 3x3 diagonal corner: top and left neighbors are lit (255), center is dark (0).
    // Scale2x must bevel top-left subpixel E0 to 255 while keeping E3 dark.
    const std::array<u8, 9> diag{
        0u, 255u, 0u, 255u, 0u, 0u, 0u, 0u, 0u,
    };
    const GlyphImageAlpha out_diag = upscale_glyph_scale2x_alpha(diag, 3u, 3u);
    REQUIRE(out_diag.width == 6u);
    REQUIRE(out_diag.height == 6u);
    CHECK(out_diag.pixels[2u * 6u + 2u] == 255u); // E0 of (1, 1)
    CHECK(out_diag.pixels[3u * 6u + 3u] == 0u);   // E3 of (1, 1)

    CHECK(upscale_glyph_scale2x_alpha(diag, 0u, 3u).pixels.empty());
    CHECK(upscale_glyph_scale2x_alpha(solid, 4u, 4u).pixels.empty());
}

TEST_CASE("font_hq: scale2x RGBA produces smooth bevel pixels") {
    std::array<u8, 9u * 4u> rgba{};
    auto set_px = [&](u32 x, u32 y, u8 r, u8 g, u8 b, u8 a) {
        const usize idx = (static_cast<usize>(y) * 3u + x) * 4u;
        rgba[idx] = r;
        rgba[idx + 1u] = g;
        rgba[idx + 2u] = b;
        rgba[idx + 3u] = a;
    };
    set_px(1u, 0u, 200u, 100u, 50u, 255u);
    set_px(0u, 1u, 200u, 100u, 50u, 255u);

    const GlyphImageRgba out = upscale_glyph_scale2x_rgba(rgba, 3u, 3u);
    REQUIRE(out.width == 6u);
    REQUIRE(out.height == 6u);
    const usize e0 = (2u * 6u + 2u) * 4u;
    CHECK(out.pixels[e0] == 200u);
    CHECK(out.pixels[e0 + 1u] == 100u);
    CHECK(out.pixels[e0 + 2u] == 50u);
    CHECK(out.pixels[e0 + 3u] == 255u);
    CHECK(upscale_glyph_scale2x_rgba(rgba, 5u, 5u).pixels.empty());
}

TEST_CASE("font_hq: validates TTF/OTF/TTC signatures and tracks override revisions") {
    const std::array<u8, 12> ttf_hdr{0x00, 0x01, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x80, 0x00, 0x03, 0x00, 0x20};
    const std::array<u8, 12> otf_hdr{'O', 'T', 'T', 'O', 0x00, 0x08, 0x00, 0x80, 0x00, 0x03, 0x00, 0x00};
    const std::array<u8, 12> ttc_hdr{'t', 't', 'c', 'f', 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02};
    const std::array<u8, 12> bad_hdr{'N', 'O', 'P', 'E', 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const std::array<u8, 4> short_hdr{0x00, 0x01, 0x00, 0x00};

    const auto ttf = to_bytes(ttf_hdr);
    const auto otf = to_bytes(otf_hdr);
    const auto ttc = to_bytes(ttc_hdr);
    const auto bad = to_bytes(bad_hdr);
    const auto short_buf = to_bytes(short_hdr);

    CHECK(validate_font_bytes(ttf).format == FontFormat::TrueType);
    CHECK(validate_font_bytes(otf).format == FontFormat::OpenTypeCff);
    CHECK(validate_font_bytes(ttc).format == FontFormat::TrueTypeCollection);
    CHECK_FALSE(validate_font_bytes(bad).valid);
    CHECK_FALSE(validate_font_bytes(short_buf).valid);

    FontOverrideTracker tracker;
    Str err;
    CHECK_FALSE(tracker.has_override());
    CHECK(tracker.revision() == 0u);

    REQUIRE(tracker.apply_override("fonts/custom.ttf", ttf, err));
    CHECK(tracker.has_override());
    CHECK(tracker.revision() == 1u);
    CHECK(tracker.active_format() == FontFormat::TrueType);
    CHECK(tracker.active_sha256().size() == 64u);

    // Re-applying identical bytes is idempotent.
    REQUIRE(tracker.apply_override("fonts/custom.ttf", ttf, err));
    CHECK(tracker.revision() == 1u);

    // Invalid override preserves prior valid state.
    CHECK_FALSE(tracker.apply_override("fonts/broken.ttf", bad, err));
    CHECK_FALSE(err.empty());
    CHECK(tracker.revision() == 1u);
    CHECK(tracker.active_path() == "fonts/custom.ttf");

    REQUIRE(tracker.apply_override("fonts/alt.otf", otf, err));
    CHECK(tracker.revision() == 2u);
    CHECK(tracker.active_format() == FontFormat::OpenTypeCff);

    CHECK(tracker.clear_override());
    CHECK_FALSE(tracker.has_override());
    CHECK(tracker.revision() == 3u);
    CHECK_FALSE(tracker.clear_override());
}

} // namespace
