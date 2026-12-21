#include <bof3/types.hpp>
#include <bof3/video/surface.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3::video;
using bof3::i32;
using bof3::u16;
using bof3::u32;
using bof3::u64;
using bof3::u8;
using bof3::uptr;
using bof3::usize;

std::string hex(u64 value) {
    std::ostringstream out;
    out << "0x" << std::hex << value;
    return out.str();
}

DrawState base_draw_state() {
    DrawState state;
    state.left = 0;
    state.top = 0;
    state.right = 319;
    state.bottom = 239;
    return state;
}

u16 pixel(const Surface& surface, i32 x, i32 y) {
    std::array<u8, 2> bytes{0xAA, 0xAA};
    const Region region{x, y, 1, 1};
    REQUIRE_MESSAGE(surface.read(region, bytes), "read failed for pixel (" << x << ", " << y << ")");
    return static_cast<u16>(bytes[0]) | static_cast<u16>(static_cast<u16>(bytes[1]) << 8);
}

void upload_words(Surface& surface, Region region, std::span<const u16> words, std::string_view context) {
    REQUIRE_MESSAGE((region.w > 0 && region.h > 0), context << ": test setup has empty upload region");
    const usize expected = static_cast<usize>(region.w) * static_cast<usize>(region.h);
    REQUIRE_MESSAGE(words.size() == expected, context << ": upload word count does not match region");
    std::vector<u8> bytes(words.size() * 2);
    for (usize i = 0; i < words.size(); ++i) {
        bytes[i * 2] = static_cast<u8>(words[i] & 0xFFu);
        bytes[i * 2 + 1] = static_cast<u8>(words[i] >> 8u);
    }
    REQUIRE_MESSAGE(surface.upload(region, bytes), "upload failed: " << context);
}

void upload_word(Surface& surface, Region region, u16 word, std::string_view context) {
    const std::array<u16, 1> words{word};
    upload_words(surface, region, words, context);
}

void draw_command(Surface& surface, std::span<const u32> words, std::string_view context) {
    const usize consumed = surface.draw(words);
    REQUIRE_MESSAGE(consumed == words.size(),
                    context << ": draw consumed " << consumed << " of " << words.size() << " words");
}

struct Rendered {
    u32 scale{};
    std::vector<u8> rgba;
};

Rendered render_region(const Surface& surface, Region area) {
    REQUIRE_MESSAGE((area.w > 0 && area.h > 0), "test requested an invalid render area");
    const View view{.area = area};
    const u32 scale = surface.scale(view.format);
    const usize samples = static_cast<usize>(area.w) * static_cast<usize>(area.h) * scale * scale;
    std::vector<u8> rgba(samples * 4, 0xA5);
    REQUIRE_MESSAGE(surface.render(view, rgba), "render rejected an exact-size buffer for area "
                                                    << area.w << "x" << area.h << " at scale " << scale);
    return {scale, std::move(rgba)};
}

u32 display_rgb(const Surface& surface, i32 x, i32 y) {
    const auto rendered = render_region(surface, Region{x, y, 1, 1});
    REQUIRE_MESSAGE(rendered.scale == 1u, "display read requires a 1x render");
    REQUIRE_MESSAGE((rendered.rgba.size() == 4 && rendered.rgba[3] == 0xFFu),
                    "display render must produce opaque RGBA");
    return (static_cast<u32>(rendered.rgba[0]) << 16u) | (static_cast<u32>(rendered.rgba[1]) << 8u) | rendered.rgba[2];
}

u32 rgba15(u32 source) {
    const auto expand = [](u32 x) { return ((x & 31u) << 3) | ((x & 31u) >> 2); };
    return expand(source) | (expand(source >> 5) << 8) | (expand(source >> 10) << 16) |
           ((source & 0x8000u) ? 0xff000000u : 0u);
}

u16 detail_color(u32 tint, u32 dx, u32 dy) {
    const u32 r = (dx * 7u + dy + tint * 2u) & 31u;
    const u32 g = (dy * 7u + dx + tint * 4u) & 31u;
    const u32 b = (dx + 4u * dy + tint * 8u) & 31u;
    return static_cast<u16>(r | (g << 5) | (b << 10));
}

u8 expanded_channel(u32 channel) {
    return static_cast<u8>((channel * 255u + 15u) / 31u);
}

std::array<u8, 4> expanded_native(u16 word) {
    return {expanded_channel(word & 31u), expanded_channel((word >> 5) & 31u), expanded_channel((word >> 10) & 31u),
            0xFFu};
}

struct DetailRender {
    bool active{};
    std::array<std::array<u8, 4>, 16> pixels{};
};

DetailRender render_detail_samples(const Surface& surface, i32 x, i32 y) {
    const auto rendered = render_region(surface, Region{x, y, 1, 1});
    DetailRender result{.active = rendered.scale == 4u};
    if (!result.active) return result;
    for (usize sample = 0; sample < result.pixels.size(); ++sample)
        for (usize channel = 0; channel < 4; ++channel)
            result.pixels[sample][channel] = rendered.rgba[sample * 4 + channel];
    return result;
}

struct Requests {
    i32 rects{};
    i32 polys{};
    i32 wrapped{};
    i32 high_resolves{};
    i32 contains_calls{};
    i32 contains_rejects{};
    bool reject_poly{};
};

bool resolve_texture(void* context, u32 w, u32 h, const u32* source, u32* out) noexcept {
    auto& r = *static_cast<Requests*>(context);
    const auto fill_pixel = [&](u32 x, u32 y, u32 color) {
        for (u32 ry = 0; ry < 4; ++ry)
            for (u32 rx = 0; rx < 4; ++rx) out[(y * 4 + ry) * (w * 4) + x * 4 + rx] = color;
    };
    if (w == 64 && h == 26) {
        ++r.polys;
        if (source[0] != rgba15(0x8000) || source[1] != rgba15(0x8000)) return false;
        std::fill_n(out, w * h * 16, 0x00ffffffu);
        return true;
    }
    if (w == 4 && h == 1) {
        ++r.rects;
        if (source[0] == rgba15(0x8001) && source[1] == rgba15(0x8002) && source[2] == rgba15(0x8003) &&
            source[3] == rgba15(0x8004)) {
            std::fill_n(out, 4 * 16, 0x00ffffffu);
            return true;
        }
        if (source[0] == rgba15(0x8001) && source[1] == rgba15(0x8005) && source[2] == rgba15(0x8003) &&
            source[3] == rgba15(0x8004)) {
            std::fill_n(out, 4 * 16, 0x00ff0000u);
            return true;
        }
        if (source[0] == rgba15(0x8011) && source[1] == rgba15(0x8012) && source[2] == rgba15(0x8013) &&
            source[3] == rgba15(0x8014)) {
            const u32 blocks[]{0x00ff0000u, 0x0000ff00u, 0x000000ffu, 0x00ffffffu};
            for (u32 x = 0; x < 4; ++x) fill_pixel(x, 0, blocks[x]);
            return true;
        }
        return false;
    }
    if (w == 16 && h == 16) {
        ++r.wrapped;
        if (source[0] != rgba15(0x8002) || source[15] != rgba15(0x8002)) return false;
        std::fill_n(out, w * h * 16, 0x00ffffffu);
        return true;
    }
    return false;
}

bool contains_texture(void* context, u32 w, u32 h) noexcept {
    auto& r = *static_cast<Requests*>(context);
    ++r.contains_calls;
    if (r.reject_poly && w == 64 && h == 26) {
        ++r.contains_rejects;
        return false;
    }
    return true;
}

bool detail_resolve(void* context, u32 w, u32 h, const u32* source, u32* out) noexcept {
    auto& r = *static_cast<Requests*>(context);
    ++r.high_resolves;
    if (w != 16 || h != 16) return false;
    const auto write_detail = [&](u32 x, u32 y, u32 tint) {
        for (u32 dy = 0; dy < 4; ++dy) {
            for (u32 dx = 0; dx < 4; ++dx) {
                const u32 ps1 = static_cast<u32>(detail_color(tint, dx, dy)) | 0x8000u;
                out[(y * 4 + dy) * (w * 4) + x * 4 + dx] = rgba15(ps1);
            }
        }
    };
    for (u32 y = 0; y < h; ++y) {
        for (u32 x = 0; x < w; ++x) {
            const u32 native = source[y * w + x];
            if (native != rgba15(0x8002) && native != rgba15(0x8003)) return false;
            const u32 tint = native == rgba15(0x8003) ? 1u : 0u;
            write_detail(x, y, tint);
        }
    }
    return true;
}

std::array<u8, 4> replicated_rgba555(u16 word) {
    const auto channel = [](u32 value) -> u8 {
        const u32 five = value & 31u;
        return static_cast<u8>((five << 3u) | (five >> 2u));
    };
    const u32 value = word;
    return {channel(value), channel(value >> 5u), channel(value >> 10u), static_cast<u8>(0xFFu)};
}

std::vector<u8> render_rgb555_unaligned(const Surface& surface, Region area) {
    const usize bytes = static_cast<usize>(area.w) * static_cast<usize>(area.h) * 4u;
    std::vector<u8> storage(bytes + 2u, 0xA5u);
    storage.front() = 0x5Au;
    storage.back() = 0xC3u;
    std::span<u8> output(storage.data() + 1u, bytes);
    REQUIRE_MESSAGE((reinterpret_cast<uptr>(output.data()) % alignof(u32)) != 0u,
                    "render destination must be intentionally unaligned");
    const View view{.area = area, .format = DisplayFormat::Rgb555, .enabled = true};
    REQUIRE_MESSAGE(surface.render(view, output),
                    "render rejected an exact-size unaligned buffer for area " << area.w << "x" << area.h);
    CHECK_MESSAGE((storage.front() == 0x5Au && storage.back() == 0xC3u),
                  "render wrote outside its exact-size unaligned buffer");
    return storage;
}

TEST_CASE("Surface rasterizes gradients, textures, folded quads and masks") {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);

    constexpr u32 bottom = 6u << 16;
    for (const bool flip : {false, true}) {
        const u32 x0 = flip ? 8u : 0u;
        const u32 x1 = flip ? 0u : 8u;
        const u32 ramp[]{0x3800000Au, x0, 10u, x1, 5u, bottom | x0, 5u, bottom | x1};
        draw_command(surface, ramp, "vertical gradient ramp");
        CHECK_MESSAGE(pixel(surface, 1, 0) == 1, "Vertical gradient has a diagonal color seam");
        CHECK_MESSAGE(pixel(surface, 1, 5) == 0, "Vertical gradient has a diagonal color seam");
        const auto left = pixel(surface, 1, 3);
        const auto right = pixel(surface, 6, 3);
        CHECK_MESSAGE(left == right, "Vertical gradient has a diagonal color seam: pixel(1,3)="
                                         << hex(left) << " pixel(6,3)=" << hex(right));
    }

    constexpr u32 page = (8u | (1u << 5) | (2u << 7)) << 16;
    constexpr u32 row = 1u << 16;
    const std::array<u16, 2> colors{0x8002, 0x8004};
    upload_words(surface, {512, 0, 2, 1}, colors, "texture interpolation source");
    const u32 triangle[]{0x25000000u, 0u, 0u, 6u, page | 1u, 6u * row, 0u};
    draw_command(surface, triangle, "texture interpolation triangle");
    CHECK_MESSAGE(pixel(surface, 2, 1) == 0x8002, "Texture interpolation missed the half-texel boundary");
    CHECK_MESSAGE(pixel(surface, 3, 1) == 0x8004, "Texture interpolation missed the half-texel boundary");

    for (const bool constant_v : {true, false}) {
        for (const bool masked : {true, false}) {
            for (const bool transparent : {true, false}) {
                state.page = surface.page();
                state.set_mask = false;
                state.check_mask = false;
                surface.configure(state);
                surface.clear({0, 0, 16, 16}, 8, 0, 0);
                const u16 second = transparent ? 0u : 0x8004u;
                upload_word(surface, {515, constant_v ? 0 : 3, 1, 1}, second, "folded quad second texel");
                state.page = surface.page();
                state.check_mask = masked;
                surface.configure(state);
                const u32 quad[]{0x2F000000u, 0u, 0u, 16u, page, 16u * row, 0u, 0u, constant_v ? 4u : 0x404u};
                draw_command(surface, quad, "folded quad");
                const u16 expected = transparent ? 0x8003u : 0x8005u;
                const auto actual = pixel(surface, 2, 2);
                CHECK_MESSAGE(actual == expected, "Folded quad mismatch for constant_v="
                                                      << (constant_v ? "true" : "false")
                                                      << " masked=" << (masked ? "true" : "false")
                                                      << " transparent=" << (transparent ? "true" : "false")
                                                      << " expected " << hex(expected) << " got " << hex(actual));
            }
        }
    }
}

TEST_CASE("Surface replacement cache and texture bindings") {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);

    Requests requests;
    std::array<u16, 16> palette{};
    palette.fill(0x8000);
    upload_words(surface, {0, 256, 16, 1}, palette, "polygon palette");
    std::array<u16, 16 * 26> polygon_words{};
    polygon_words.fill(0x1111);
    upload_words(surface, {514, 5, 16, 26}, polygon_words, "polygon texels");

    const u32 polygon[]{
        0x25000000u,     0u, (0x4000u << 16) | (5u << 8) | 10u, 16u, (8u << 16) | (5u << 8) | 70u, 8u << 16,
        (30u << 8) | 10u};
    TextureSource source1{&requests, resolve_texture, contains_texture, 1, false};
    surface.bind(source1);
    CHECK_MESSAGE(surface.bound(), "bind did not mark the surface bound");

    requests.reject_poly = true;
    draw_command(surface, polygon, "rejected polygon");
    CHECK_MESSAGE((requests.polys == 0 && requests.contains_rejects == 1),
                  "Polygon preflight did not run before replacement: polys=" << requests.polys << " contains_rejects="
                                                                             << requests.contains_rejects);
    requests.reject_poly = false;
    draw_command(surface, polygon, "polygon first draw");
    draw_command(surface, polygon, "polygon cached draw");
    CHECK_MESSAGE(requests.polys == 1,
                  "Non-page polygon key or cache failed: expected 1 polygon resolve, got " << requests.polys);
    CHECK_MESSAGE(pixel(surface, 2, 1) == 0xFFFF, "Non-page polygon key or cache failed");

    state.page = 8;
    surface.configure(state);
    const u16 rect_palette[]{0x8001, 0x8002, 0x8003, 0x8004};
    upload_words(surface, {0, 256, 4, 1}, rect_palette, "rectangle palette");
    upload_word(surface, {512, 0, 1, 1}, 0x3210, "rectangle indices");
    const u32 rect[]{0x65000000u, 0u, 0x4000u << 16, (1u << 16) | 4u};
    draw_command(surface, rect, "palette invalidation first rect");
    draw_command(surface, rect, "palette invalidation cached rect");
    CHECK_MESSAGE(requests.rects == 1,
                  "Replacement missed palette or repeated a cached resolve: expected 1 rectangle resolve, got "
                      << requests.rects);
    CHECK_MESSAGE(pixel(surface, 1, 0) == 0xFFFF, "Replacement missed palette or repeated a cached resolve");

    const u16 changed_palette[]{0x8001, 0x8005, 0x8003, 0x8004};
    upload_words(surface, {0, 256, 4, 1}, changed_palette, "changed rectangle palette");
    draw_command(surface, rect, "changed palette rect");
    draw_command(surface, rect, "changed palette cached rect");
    CHECK_MESSAGE(requests.rects == 2,
                  "Palette upload left a stale replacement or repeated miss: expected 2 rectangle resolves, got "
                      << requests.rects);
    CHECK_MESSAGE(pixel(surface, 1, 0) == 0xFC00, "Palette upload left a stale replacement or repeated miss");

    state.page = 8;
    state.flip_x = true;
    surface.configure(state);
    const u16 flipped_palette[]{0x8000, 0x8011, 0x8012, 0x8013, 0x8014, 0x8000, 0x8000, 0x8000};
    const u16 flipped_words[]{0x3210, 0x7654};
    upload_words(surface, {0, 256, 8, 1}, flipped_palette, "flipped palette");
    upload_words(surface, {512, 0, 2, 1}, flipped_words, "flipped texels");
    const u32 flipped[]{0x65000000u, 0u, (0x4000u << 16) | 3u, (1u << 16) | 4u};
    draw_command(surface, flipped, "flipped rectangle");
    CHECK_MESSAGE(requests.rects == 3,
                  "Flipped rectangle partially replaced the wrong texels: expected 3 rectangle resolves, got "
                      << requests.rects);
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0xFFFF, "Flipped rectangle partially replaced the wrong texels");
    CHECK_MESSAGE(pixel(surface, 1, 0) == 0x801F, "Flipped rectangle partially replaced the wrong texels");
    CHECK_MESSAGE(pixel(surface, 2, 0) == 0x83E0, "Flipped rectangle partially replaced the wrong texels");
    CHECK_MESSAGE(pixel(surface, 3, 0) == 0xFC00, "Flipped rectangle partially replaced the wrong texels");

    state.page = 0;
    state.flip_x = false;
    surface.configure(state);
    const u16 wrap_palette[]{0x8003, 0x8002};
    upload_words(surface, {0, 256, 2, 1}, wrap_palette, "wrapped palette");
    std::array<u16, 4 * 16> wrap_low{};
    std::array<u16, 4 * 16> wrap_high{};
    wrap_high.fill(0x1111);
    upload_words(surface, {512, 0, 4, 16}, wrap_low, "wrapped low texels");
    upload_words(surface, {572, 0, 4, 16}, wrap_high, "wrapped high texels");
    const u32 sprite[]{0x2D000000u,       0u,      (0x4000u << 16) | 240u, 16u, 8u << 16, 16u << 16, (16u << 8) | 240u,
                       (16u << 16) | 16u, 16u << 8};
    draw_command(surface, sprite, "wrapped sprite");
    CHECK_MESSAGE(requests.wrapped == 1,
                  "Wrapped sprite UV did not request or render the 16x16 key: expected 1 resolve, got "
                      << requests.wrapped);
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0xFFFF, "Wrapped sprite UV did not request or render the 16x16 key");
    CHECK_MESSAGE(pixel(surface, 15, 15) == 0xFFFF, "Wrapped sprite UV did not request or render the 16x16 key");

    surface.unbind();
    CHECK_MESSAGE(!surface.bound(), "unbind did not clear the bound state");
    surface.bind(source1);
    draw_command(surface, sprite, "stable generation sprite");
    CHECK_MESSAGE(requests.wrapped == 1,
                  "Stable pack generation missed the sprite cache: expected 1 resolve, got " << requests.wrapped);

    TextureSource source2{&requests, resolve_texture, contains_texture, 2, false};
    surface.bind(source2);
    draw_command(surface, sprite, "reloaded generation sprite");
    CHECK_MESSAGE(requests.wrapped == 2,
                  "Pack reload reused a stale sprite: expected 2 resolves, got " << requests.wrapped);

    Requests other;
    source2.context = &other;
    surface.bind(source2);
    draw_command(surface, sprite, "second pack with the same generation");
    CHECK_MESSAGE(other.wrapped == 1, "cache crossed texture sources");

    surface.unbind();
    draw_command(surface, sprite, "unbound sprite");
    CHECK_MESSAGE(requests.wrapped == 2,
                  "Replacement survived unbinding: unexpected extra resolve count " << requests.wrapped);
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x8002, "Replacement survived unbinding");
    // Without a replacement the original U interpolates from 240 to 0.
    // The right edge samples the low words at page 8, palette entry 0.
    CHECK_MESSAGE(pixel(surface, 15, 15) == 0x8003, "Unbound sprite lost the native UV gradient");
}

TEST_CASE("Surface high-resolution detail replacement") {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);

    const u16 wrap_palette[]{0x8003, 0x8002};
    upload_words(surface, {0, 256, 2, 1}, wrap_palette, "high-resolution palette");
    std::array<u16, 4 * 16> wrap_low{};
    std::array<u16, 4 * 16> wrap_high{};
    wrap_high.fill(0x1111);
    upload_words(surface, {512, 0, 4, 16}, wrap_low, "high-resolution low texels");
    upload_words(surface, {572, 0, 4, 16}, wrap_high, "high-resolution high texels");
    const u32 sprite[]{0x2D000000u,       0u,      (0x4000u << 16) | 240u, 16u, 8u << 16, 16u << 16, (16u << 8) | 240u,
                       (16u << 16) | 16u, 16u << 8};

    Requests requests;
    TextureSource source3{&requests, detail_resolve, contains_texture, 3, true};
    surface.bind(source3);
    draw_command(surface, sprite, "high-resolution sprite");
    CHECK_MESSAGE(requests.high_resolves == 1,
                  "High-resolution sprite lost native readback or detail: expected 1 detail resolve, got "
                      << requests.high_resolves);
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x8002, "High-resolution sprite lost native readback or detail");
    {
        const auto detail = render_detail_samples(surface, 0, 0);
        REQUIRE_MESSAGE(detail.active, "High-resolution sprite lost native readback or detail: 4x detail render "
                                       "unavailable at (0, 0)");
        for (u32 dy = 0; dy < 4; ++dy) {
            for (u32 dx = 0; dx < 4; ++dx) {
                const auto expected = expanded_native(static_cast<u16>(detail_color(0, dx, dy) | 0x8000u));
                const auto& actual = detail.pixels[dy * 4u + dx];
                for (usize channel = 0; channel < actual.size(); ++channel)
                    CHECK_MESSAGE(actual[channel] == expected[channel],
                                  "High-resolution sprite lost native readback or detail: detail sample ("
                                      << dx << ", " << dy << ") at (0, 0) expected " << hex(expected[channel])
                                      << ", got " << hex(actual[channel]));
            }
        }
    }

    const u16 detail_palette[]{0x8000, 0x8003};
    upload_words(surface, {16, 256, 2, 1}, detail_palette, "overlap detail palette");
    std::array<u16, 4 * 16> detail_words{};
    detail_words.fill(0x1111);
    upload_words(surface, {636, 0, 4, 16}, detail_words, "overlap detail texels");
    const u32 overlap_sprite[]{0x2D000000u,      (8u << 16) | 8u,   (0x4001u << 16) | 240u, (8u << 16) | 24u, 9u << 16,
                               (24u << 16) | 8u, (16u << 8) | 240u, (24u << 16) | 24u,      16u << 8};
    draw_command(surface, overlap_sprite, "overlapping high-resolution sprite");
    CHECK_MESSAGE(requests.high_resolves == 2,
                  "High-resolution overlap kept the covered detail: expected 2 detail resolves, got "
                      << requests.high_resolves);
    CHECK_MESSAGE(pixel(surface, 8, 8) == 0x8003, "High-resolution overlap kept the covered detail");
    {
        const auto detail = render_detail_samples(surface, 8, 8);
        REQUIRE_MESSAGE(detail.active,
                        "High-resolution overlap kept the covered detail: 4x detail render unavailable at (8, 8)");
        for (u32 dy = 0; dy < 4; ++dy) {
            for (u32 dx = 0; dx < 4; ++dx) {
                const auto expected = expanded_native(static_cast<u16>(detail_color(1, dx, dy) | 0x8000u));
                const auto& actual = detail.pixels[dy * 4u + dx];
                for (usize channel = 0; channel < actual.size(); ++channel)
                    CHECK_MESSAGE(actual[channel] == expected[channel],
                                  "High-resolution overlap kept the covered detail: detail sample ("
                                      << dx << ", " << dy << ") at (8, 8) expected " << hex(expected[channel])
                                      << ", got " << hex(actual[channel]));
            }
        }
    }
    {
        const auto detail = render_detail_samples(surface, 0, 0);
        REQUIRE_MESSAGE(detail.active, "High-resolution overlap kept the covered detail: 4x detail render "
                                       "unavailable at (0, 0)");
        for (u32 dy = 0; dy < 4; ++dy) {
            for (u32 dx = 0; dx < 4; ++dx) {
                const auto expected = expanded_native(static_cast<u16>(detail_color(0, dx, dy) | 0x8000u));
                const auto& actual = detail.pixels[dy * 4u + dx];
                for (usize channel = 0; channel < actual.size(); ++channel)
                    CHECK_MESSAGE(actual[channel] == expected[channel],
                                  "High-resolution overlap kept the covered detail: detail sample ("
                                      << dx << ", " << dy << ") at (0, 0) expected " << hex(expected[channel])
                                      << ", got " << hex(actual[channel]));
            }
        }
    }

    TextureSource source4{&requests, detail_resolve, contains_texture, 4, true};
    surface.bind(source4);
    {
        const auto detail = render_detail_samples(surface, 0, 0);
        REQUIRE_MESSAGE(detail.active, "Generation reload kept stale detail active: expected active high-resolution "
                                       "display at (0, 0)");
        const auto expected = expanded_native(0x8002u);
        for (usize sample = 0; sample < detail.pixels.size(); ++sample)
            for (usize channel = 0; channel < 4; ++channel)
                CHECK_MESSAGE(detail.pixels[sample][channel] == expected[channel],
                              "Generation reload kept stale detail active: flat sample "
                                  << sample << " at (0, 0) expected " << hex(expected[channel]) << ", got "
                                  << hex(detail.pixels[sample][channel]));
    }

    draw_command(surface, sprite, "reloaded high-resolution sprite");
    CHECK_MESSAGE(requests.high_resolves == 3,
                  "Generation reload reused the cached replacement: expected 3 detail resolves, got "
                      << requests.high_resolves);
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x8002, "Generation reload reused the cached replacement");
    {
        const auto detail = render_detail_samples(surface, 0, 0);
        REQUIRE_MESSAGE(detail.active,
                        "Generation reload reused the cached replacement: 4x detail render unavailable at (0, 0)");
        for (u32 dy = 0; dy < 4; ++dy) {
            for (u32 dx = 0; dx < 4; ++dx) {
                const auto expected = expanded_native(static_cast<u16>(detail_color(0, dx, dy) | 0x8000u));
                const auto& actual = detail.pixels[dy * 4u + dx];
                for (usize channel = 0; channel < actual.size(); ++channel)
                    CHECK_MESSAGE(actual[channel] == expected[channel],
                                  "Generation reload reused the cached replacement: detail sample ("
                                      << dx << ", " << dy << ") at (0, 0) expected " << hex(expected[channel])
                                      << ", got " << hex(actual[channel]));
            }
        }
    }

    surface.bind({.high_resolution = true});
    {
        const auto detail = render_detail_samples(surface, 0, 0);
        REQUIRE_MESSAGE(detail.active, "Unversioned source retained another pack's display: expected active "
                                       "high-resolution display at (0, 0)");
        const auto expected = expanded_native(0x8002u);
        for (usize sample = 0; sample < detail.pixels.size(); ++sample)
            for (usize channel = 0; channel < 4; ++channel)
                CHECK_MESSAGE(detail.pixels[sample][channel] == expected[channel],
                              "Unversioned source retained another pack's display: flat sample "
                                  << sample << " at (0, 0) expected " << hex(expected[channel]) << ", got "
                                  << hex(detail.pixels[sample][channel]));
    }
    surface.bind(source4);
    draw_command(surface, sprite, "rebind after unversioned source");
    CHECK_MESSAGE(requests.high_resolves == 4, "unversioned bind failed to invalidate cached pixels");

    surface.clear({0, 0, 16, 16}, 0, 0, 0);
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0, "Clear left stale high-resolution detail");
    {
        const auto detail = render_detail_samples(surface, 0, 0);
        REQUIRE_MESSAGE(detail.active, "Clear left stale high-resolution detail: expected active high-resolution "
                                       "display at (0, 0)");
        const auto expected = expanded_native(0);
        for (usize sample = 0; sample < detail.pixels.size(); ++sample)
            for (usize channel = 0; channel < 4; ++channel)
                CHECK_MESSAGE(detail.pixels[sample][channel] == expected[channel],
                              "Clear left stale high-resolution detail: flat sample "
                                  << sample << " at (0, 0) "
                                  << "expected " << hex(expected[channel]) << ", got "
                                  << hex(detail.pixels[sample][channel]));
    }

    surface.bind({});
    CHECK_MESSAGE((surface.scale() == 1u && surface.scale(DisplayFormat::Rgb24) == 1u),
                  "Disabled high-resolution detail was not released: scale()="
                      << surface.scale() << " scale(DisplayFormat::Rgb24)=" << surface.scale(DisplayFormat::Rgb24));
    const auto rendered = render_region(surface, Region{0, 0, 1, 1});
    const std::array<u8, 4> black{0, 0, 0, 0xFF};
    CHECK_MESSAGE((rendered.scale == 1u && rendered.rgba == std::vector<u8>(black.begin(), black.end())),
                  "Disabled high-resolution detail was not released: 1x render did not use native pixels");
}

TEST_CASE("Surface display precision and snapshots") {
    Surface surface;
    DrawState state = base_draw_state();
    state.page = 0;
    state.set_mask = false;
    state.check_mask = false;
    surface.configure(state);

    state.page = 1u << 5;
    surface.configure(state);
    surface.clear({0, 0, 8, 8}, 80, 80, 80);
    const u32 add_rect[]{0x6A505050u, 0u};
    draw_command(surface, add_rect, "hardware blend add rect");
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x5294, "Hardware blend changed native readback or display precision");
    CHECK_MESSAGE(display_rgb(surface, 0, 0) == 0xA4A4A4,
                  "Hardware blend changed native readback or display precision");
    surface.move({0, 0, 1, 1}, 4, 0);
    CHECK_MESSAGE(pixel(surface, 4, 0) == 0x5294, "MoveImage lost display precision or native pixels");
    CHECK_MESSAGE(display_rgb(surface, 4, 0) == 0xA4A4A4, "MoveImage lost display precision or native pixels");

    state.page = 2u << 5;
    surface.configure(state);
    surface.clear({0, 0, 8, 8}, 24, 24, 24);
    const u32 sub_rect[]{0x6A080808u, 0u};
    draw_command(surface, sub_rect, "hardware blend subtract rect");
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x0842, "Hardware subtract used 5-bit display math");
    CHECK_MESSAGE(display_rgb(surface, 0, 0) == 0x111111, "Hardware subtract used 5-bit display math");

    state.page = 3u << 5;
    surface.configure(state);
    surface.clear({0, 0, 8, 8}, 80, 80, 80);
    draw_command(surface, add_rect, "hardware blend quarter-add rect");
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x318C, "Hardware quarter-add used 5-bit display math");
    CHECK_MESSAGE(display_rgb(surface, 0, 0) == 0x626262, "Hardware quarter-add used 5-bit display math");

    state.page = 0;
    surface.configure(state);
    surface.clear({0, 0, 8, 8}, 80, 80, 80);
    draw_command(surface, add_rect, "software average blend rect");
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x294A, "Software average blend stopped using 5-bit math");
    CHECK_MESSAGE(display_rgb(surface, 0, 0) == 0x525252, "Software average blend stopped using 5-bit math");

    state.page = 0;
    surface.configure(state);
    upload_word(surface, {0, 0, 1, 1}, 0x0018, "bit-replicated load word");
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x0018, "LoadImage did not preserve bit-replicated display color");
    CHECK_MESSAGE(display_rgb(surface, 0, 0) == 0xC60000, "LoadImage did not preserve bit-replicated display color");
    surface.move({0, 0, 1, 1}, 6, 0);
    CHECK_MESSAGE(pixel(surface, 6, 0) == 0x0018, "MoveImage did not copy bit-replicated display color");
    CHECK_MESSAGE(display_rgb(surface, 6, 0) == 0xC60000, "MoveImage did not copy bit-replicated display color");

    state.page = 1u << 5;
    surface.configure(state);
    const u32 add_20[]{0x6A505050u, (20u << 16) | 20u};
    surface.clear({20, 20, 1, 1}, 80, 80, 80);
    draw_command(surface, add_20, "chained hardware add first");
    draw_command(surface, add_20, "chained hardware add second");
    CHECK_MESSAGE(pixel(surface, 20, 20) == 0x7BDE, "Chained hardware add lost custom display state");
    CHECK_MESSAGE(display_rgb(surface, 20, 20) == 0xF6F6F6, "Chained hardware add lost custom display state");
    surface.bind({.high_resolution = true});
    const auto enlarged = render_region(surface, {20, 20, 1, 1});
    for (usize i = 0; i < enlarged.rgba.size(); ++i)
        CHECK_MESSAGE(enlarged.rgba[i] == (i % 4 == 3 ? 255 : 246), "unmodified 4x sample changed display precision");
    surface.bind({});

    upload_word(surface, {21, 20, 1, 1}, 0x0018, "lazy add target");
    const u32 add_21[]{0x6A505050u, (20u << 16) | 21u};
    draw_command(surface, add_21, "hardware add over bit-replicated pixel");
    CHECK_MESSAGE(pixel(surface, 21, 20) == 0x295F, "Hardware add did not widen the bit-replicated display pixel");
    CHECK_MESSAGE(display_rgb(surface, 21, 20) == 0xFF5252,
                  "Hardware add did not widen the bit-replicated display pixel");

    upload_word(surface, {22, 20, 1, 1}, 0x0018, "opaque rect target");
    state.page = 0;
    surface.configure(state);
    const u32 opaque_rect[]{0x600000C7u, (20u << 16) | 22u, (1u << 16) | 1u};
    draw_command(surface, opaque_rect, "opaque rect normalized display");
    CHECK_MESSAGE(pixel(surface, 22, 20) == 0x0018, "Opaque draw did not return the pixel to normalized display");
    CHECK_MESSAGE(display_rgb(surface, 22, 20) == 0xC50000,
                  "Opaque draw did not return the pixel to normalized display");

    state.page = 1u << 5;
    surface.configure(state);
    upload_word(surface, {23, 20, 1, 1}, 0x8018, "masked bit-replicated load");
    CHECK_MESSAGE(pixel(surface, 23, 20) == 0x8018, "Masked pixel did not keep its bit-replicated display");
    CHECK_MESSAGE(display_rgb(surface, 23, 20) == 0xC60000, "Masked pixel did not keep its bit-replicated display");
    state.check_mask = true;
    surface.configure(state);
    const u32 masked_add[]{0x6A505050u, (20u << 16) | 23u};
    draw_command(surface, masked_add, "masked skip add");
    CHECK_MESSAGE(pixel(surface, 23, 20) == 0x8018, "Mask-skipped pixel changed display state");
    CHECK_MESSAGE(display_rgb(surface, 23, 20) == 0xC60000, "Mask-skipped pixel changed display state");
    state.check_mask = false;
    surface.configure(state);

    const u16 skip_palette[]{0x0000, 0x8002, 0x8003, 0x8004};
    upload_words(surface, {0, 256, 4, 1}, skip_palette, "transparent skip palette");
    upload_word(surface, {512, 0, 1, 1}, 0x3210, "transparent skip indices");
    surface.clear({24, 20, 4, 1}, 80, 80, 80);
    upload_word(surface, {24, 20, 1, 1}, 0x0018, "transparent skip target");
    state.page = 8u | (1u << 5);
    surface.configure(state);
    const u32 skip_rect[]{0x67000000u, (20u << 16) | 24u, 0x4000u << 16, (1u << 16) | 4u};
    draw_command(surface, skip_rect, "transparent skip rect");
    CHECK_MESSAGE(pixel(surface, 24, 20) == 0x0018, "Transparent texel changed skipped display state or raw blend");
    CHECK_MESSAGE(display_rgb(surface, 24, 20) == 0xC60000,
                  "Transparent texel changed skipped display state or raw blend");
    CHECK_MESSAGE(pixel(surface, 25, 20) == 0xA94C, "Transparent texel changed skipped display state or raw blend");
    CHECK_MESSAGE(display_rgb(surface, 25, 20) == 0x625252,
                  "Transparent texel changed skipped display state or raw blend");
    state.page = 0;
    surface.configure(state);

    TextureSource detail_source{};
    detail_source.resolve = [](void*, u32, u32, const u32*, u32*) noexcept { return false; };
    detail_source.contains = [](void*, u32, u32) noexcept { return true; };
    detail_source.generation = 5;
    detail_source.high_resolution = true;
    surface.bind(detail_source);
    CHECK_MESSAGE(surface.bound(), "high-resolution display shadow bind failed");
    surface.clear({20, 21, 2, 1}, 199, 0, 0);
    upload_word(surface, {20, 21, 1, 1}, 0x0018, "detail display shadow target");
    state.page = 1u << 5;
    surface.configure(state);
    const u32 detail_add[]{0x6A505050u, (21u << 16) | 20u};
    draw_command(surface, detail_add, "detail display shadow add");
    state.page = 0;
    surface.configure(state);
    surface.bind({});
    CHECK_MESSAGE(pixel(surface, 20, 21) == 0x295F, "High-resolution display shadow lost lazy mode state");
    CHECK_MESSAGE(display_rgb(surface, 20, 21) == 0xFF5252, "High-resolution display shadow lost lazy mode state");
    CHECK_MESSAGE(pixel(surface, 21, 21) == 0x0018, "High-resolution display shadow lost lazy mode state");
    CHECK_MESSAGE(display_rgb(surface, 21, 21) == 0xC50000, "High-resolution display shadow lost lazy mode state");

    upload_word(surface, {30, 20, 1, 1}, 0x0018, "snapshot display target");
    std::vector<u8> snapshot(native_bytes);
    REQUIRE_MESSAGE(surface.read({0, 0, width, height}, snapshot), "CaptureSnapshot failed for display mode check");
    surface.clear({30, 20, 1, 1}, 0, 0, 0);
    CHECK_MESSAGE(pixel(surface, 30, 20) == 0, "Clear did not return display to normalized native");
    CHECK_MESSAGE(display_rgb(surface, 30, 20) == 0, "Clear did not return display to normalized native");
    REQUIRE_MESSAGE(surface.restore(snapshot),
                    "RestoreSnapshot did not restore bit-replicated display mode: restore failed");
    CHECK_MESSAGE(pixel(surface, 30, 20) == 0x0018, "RestoreSnapshot did not restore bit-replicated display mode");
    CHECK_MESSAGE(display_rgb(surface, 30, 20) == 0xC60000,
                  "RestoreSnapshot did not restore bit-replicated display mode");
}

TEST_CASE("Surface malformed payloads") {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);

    const Region region{0, 0, 2, 1};
    const std::array<u8, 4> valid{0x02, 0x80, 0x04, 0x80};
    REQUIRE_MESSAGE(surface.upload(region, valid), "malformed payload setup: valid upload failed");
    std::array<u8, 4> readback{};
    REQUIRE_MESSAGE(surface.read(region, readback), "malformed payload setup: valid read failed");
    CHECK_MESSAGE(readback == valid, "little-endian readback mismatch for valid payload");

    const std::array<u8, 3> short_upload{0x11, 0x22, 0x33};
    const std::array<u8, 5> long_upload{0x11, 0x22, 0x33, 0x44, 0x55};
    CHECK_MESSAGE(!surface.upload(region, short_upload), "upload accepted a short payload");
    CHECK_MESSAGE(!surface.upload(region, long_upload), "upload accepted an oversized payload");
    CHECK_MESSAGE(!surface.upload(region, std::span<const u8>{}), "upload accepted an empty payload");
    std::array<u8, 4> unchanged{};
    REQUIRE_MESSAGE(surface.read(region, unchanged), "read failed after rejected uploads");
    CHECK_MESSAGE(unchanged == valid, "rejected upload modified native pixels");

    std::array<u8, 3> short_read{0xAA, 0xAA, 0xAA};
    std::array<u8, 5> long_read{0xAA, 0xAA, 0xAA, 0xAA, 0xAA};
    CHECK_MESSAGE(!surface.read(region, short_read), "read accepted a short buffer");
    CHECK_MESSAGE(!surface.read(region, long_read), "read accepted an oversized buffer");
    CHECK_MESSAGE(!surface.read(region, std::span<u8>{}), "read accepted an empty buffer");

    std::vector<u8> snapshot(native_bytes);
    REQUIRE_MESSAGE(surface.read({0, 0, width, height}, snapshot), "read rejected the full native payload");
    std::vector<u8> too_small(native_bytes - 2, 0);
    std::vector<u8> too_large(native_bytes + 2, 0);
    surface.clear({0, 0, 1, 1}, 255, 255, 255);
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x7FFF, "malformed restore setup did not change the sentinel pixel");
    CHECK_MESSAGE(!surface.restore(too_small), "restore accepted a short payload");
    CHECK_MESSAGE(!surface.restore(too_large), "restore accepted an oversized payload");
    CHECK_MESSAGE(!surface.restore(std::span<const u8>{}), "restore accepted an empty payload");
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x7FFF, "rejected restore modified native pixels");
    REQUIRE_MESSAGE(surface.restore(snapshot), "restore rejected the full native payload");
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x8002, "valid restore did not recover native pixels");
}

TEST_CASE("Surface render buffer sizes and repeatability") {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);
    surface.clear({0, 0, 4, 4}, 200, 100, 50);

    View view;
    view.area = {0, 0, 4, 4};
    view.enabled = true;
    view.format = DisplayFormat::Rgb555;
    CHECK_MESSAGE((surface.scale() == 1u && surface.scale(DisplayFormat::Rgb24) == 1u),
                  "fresh surface scale must be 1 for both color modes");
    const usize normal_size = 4u * 4u * 4u;
    std::vector<u8> first(normal_size);
    std::vector<u8> second(normal_size);
    REQUIRE_MESSAGE(surface.render(view, first), "render rejected the exact 1x buffer");
    REQUIRE_MESSAGE(surface.render(view, second), "repeated render rejected the exact 1x buffer");
    CHECK_MESSAGE(first == second, "repeated render produced different bytes");
    std::vector<u8> undersized(normal_size - 1);
    std::vector<u8> oversized(normal_size + 1);
    CHECK_MESSAGE(!surface.render(view, undersized), "render accepted an undersized 1x buffer");
    CHECK_MESSAGE(!surface.render(view, oversized), "render accepted an oversized 1x buffer");
    CHECK_MESSAGE(!surface.render(view, std::span<u8>{}), "render accepted an empty buffer");

    TextureSource source{};
    source.resolve = [](void*, u32, u32, const u32*, u32*) noexcept { return false; };
    source.contains = [](void*, u32, u32) noexcept { return true; };
    source.generation = 1;
    source.high_resolution = true;
    surface.bind(source);
    CHECK_MESSAGE(surface.bound(), "high-resolution bind failed");
    CHECK_MESSAGE(surface.scale() == 4u, "high-resolution bind did not select 4x detail scale");
    CHECK_MESSAGE(surface.scale(DisplayFormat::Rgb24) == 1u, "rgb24 ignored the high-resolution detail scale");

    View detail_view;
    detail_view.area = {0, 0, 2, 2};
    detail_view.enabled = true;
    detail_view.format = DisplayFormat::Rgb555;
    const usize detail_size = 2u * 2u * 4u * 4u * 4u;
    std::vector<u8> detail_first(detail_size);
    std::vector<u8> detail_second(detail_size);
    REQUIRE_MESSAGE(surface.render(detail_view, detail_first), "render rejected the exact 4x detail buffer");
    REQUIRE_MESSAGE(surface.render(detail_view, detail_second), "repeated render rejected the exact 4x detail buffer");
    CHECK_MESSAGE(detail_first == detail_second, "repeated 4x detail render produced different bytes");
    std::vector<u8> detail_undersized(detail_size - 1);
    std::vector<u8> detail_oversized(detail_size + 1);
    CHECK_MESSAGE(!surface.render(detail_view, detail_undersized), "render accepted an undersized 4x buffer");
    CHECK_MESSAGE(!surface.render(detail_view, detail_oversized), "render accepted an oversized 4x buffer");

    View rgb24_view = detail_view;
    rgb24_view.format = DisplayFormat::Rgb24;
    const usize rgb24_size = 2u * 2u * 4u;
    std::vector<u8> rgb24_first(rgb24_size);
    std::vector<u8> rgb24_second(rgb24_size);
    REQUIRE_MESSAGE(surface.render(rgb24_view, rgb24_first), "render rejected the exact rgb24 buffer");
    REQUIRE_MESSAGE(surface.render(rgb24_view, rgb24_second), "repeated render rejected the exact rgb24 buffer");
    CHECK_MESSAGE(rgb24_first == rgb24_second, "repeated rgb24 render produced different bytes");
    std::vector<u8> rgb24_undersized(rgb24_size - 1);
    std::vector<u8> rgb24_oversized(rgb24_size + 1);
    CHECK_MESSAGE(!surface.render(rgb24_view, rgb24_undersized), "render accepted an undersized rgb24 buffer");
    CHECK_MESSAGE(!surface.render(rgb24_view, rgb24_oversized), "render accepted an oversized rgb24 buffer");

    surface.unbind();
    CHECK_MESSAGE(!surface.bound(), "unbind did not clear the bound state");
    CHECK_MESSAGE(surface.scale() == 4u, "unbind discarded detail before deferred presentation");
    CHECK_MESSAGE((surface.render(detail_view, detail_second) && detail_first == detail_second),
                  "unbind changed the pending display");
    surface.bind({});
    CHECK_MESSAGE(surface.scale() == 1u, "empty bindings did not disable high-resolution detail");
}

TEST_CASE("Surface packet boundaries") {
    Surface surface;
    const u32 register_write[]{0xe00000ff, 0, 0x10001};
    CHECK_MESSAGE(!surface.draw(register_write), "non-primitive command reached triangle setup");
    const u32 truncated_sprite[]{0x65000000, 0, 0};
    CHECK_MESSAGE(!surface.draw(truncated_sprite), "rectangle missing its dimensions was consumed");
    const u32 truncated_line[]{0x480000ff, 0, 1, 2, 0x6800ff00, 3};
    CHECK_MESSAGE(!surface.draw(truncated_line), "missing line terminator consumed the next draw");
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0, "invalid command changed the display");
    constexpr std::array<u32, 7> commands{0x480000ff, 0, 1, 2, 0x55555555, 0x6800ff00, 3};
    CHECK_MESSAGE(surface.draw(commands) == 5, "line consumed an extra primitive");
    CHECK_MESSAGE(surface.draw(std::span(commands).subspan(5)) == 2, "tile following line could not be decoded");
    CHECK_MESSAGE(pixel(surface, 0, 0) == 0x001f, "valid polyline failed");
    CHECK_MESSAGE(pixel(surface, 3, 0) == 0x03e0, "tile following polyline failed");
}

TEST_CASE("Surface wrapped texture page") {
    Surface surface;
    surface.configure({.page = 0x10f});
    upload_word(surface, {1023, 0, 1, 1}, 0x8001, "end of direct texture row");
    upload_word(surface, {0, 0, 1, 1}, 0x8002, "start of direct texture row");
    u32 calls{};
    const auto resolve = [](void* context, u32 w, u32 h, const u32* input, u32* out) noexcept {
        ++*static_cast<u32*>(context);
        if (w != 2 || h != 1 || input[0] != rgba15(0x8001) || input[1] != rgba15(0x8002)) return false;
        std::fill_n(out, 32, 0xff00ff00u);
        return true;
    };
    surface.bind({&calls, resolve, nullptr, 1, false});
    const u32 sprite[]{0x65000000, 0x10000, 63, 0x10002};
    draw_command(surface, sprite, "right edge page");
    draw_command(surface, sprite, "cached right edge page");
    CHECK_MESSAGE(calls == 1, "right edge page missed the cache");
    CHECK_MESSAGE(pixel(surface, 1, 1) == 0x83e0, "wrapped sample failed to pick up replacement");
    upload_word(surface, {0, 0, 1, 1}, 0x8003, "modified wrapped word");
    draw_command(surface, sprite, "wrapped invalidation");
    CHECK_MESSAGE(calls == 2, "wrapped word did not invalidate replacement");
    CHECK_MESSAGE(pixel(surface, 1, 1) == 0x8003, "wrapped lookup did not fall back to source");
}

TEST_CASE("Surface instance isolation") {
    Surface first;
    Surface second;
    DrawState first_state = base_draw_state();
    DrawState second_state = base_draw_state();
    first.configure(first_state);
    second.configure(second_state);
    CHECK_MESSAGE((first.page() == 0 && second.page() == 0), "fresh surfaces must start on texture page 0");

    first.clear({0, 0, 16, 16}, 255, 0, 0);
    second.clear({0, 0, 16, 16}, 0, 0, 255);
    CHECK_MESSAGE(pixel(first, 0, 0) == 0x001F, "clear state leaked across surface instances");
    CHECK_MESSAGE(pixel(second, 0, 0) == 0x7C00, "clear state leaked across surface instances");

    upload_word(first, {10, 10, 1, 1}, 0x8002, "first instance upload");
    upload_word(second, {10, 10, 1, 1}, 0x8004, "second instance upload");
    CHECK_MESSAGE(pixel(first, 10, 10) == 0x8002, "upload state leaked across surface instances");
    CHECK_MESSAGE(pixel(second, 10, 10) == 0x8004, "upload state leaked across surface instances");
    first.move({10, 10, 1, 1}, 12, 10);
    CHECK_MESSAGE(pixel(first, 12, 10) == 0x8002, "move did not update the first instance");
    CHECK_MESSAGE(pixel(second, 12, 10) == 0x7C00, "move state leaked across surface instances");

    first_state.page = 0x128;
    first.configure(first_state);
    CHECK_MESSAGE(first.page() == 0x128, "configure did not update the first texture page");
    CHECK_MESSAGE(second.page() == 0, "texture page leaked across surface instances");

    TextureSource source{};
    source.resolve = [](void*, u32, u32, const u32*, u32*) noexcept { return false; };
    source.contains = [](void*, u32, u32) noexcept { return true; };
    source.generation = 1;
    source.high_resolution = true;
    first.bind(source);
    CHECK_MESSAGE((first.bound() && !second.bound()), "texture binding leaked across surface instances");
    CHECK_MESSAGE((first.scale() == 4u && second.scale() == 1u),
                  "high-resolution detail state leaked across surface instances");
    first.unbind();
    CHECK_MESSAGE((!first.bound() && second.scale() == 1u), "unbind leaked across surface instances");

    upload_word(first, {20, 20, 1, 1}, 0x8000, "first instance mask pixel");
    upload_word(second, {20, 20, 1, 1}, 0x8000, "second instance mask pixel");
    first_state = base_draw_state();
    first_state.check_mask = true;
    first.configure(first_state);
    second_state = base_draw_state();
    second_state.check_mask = false;
    second.configure(second_state);
    const u32 opaque[]{0x600000C7u, (20u << 16) | 20u, (1u << 16) | 1u};
    draw_command(first, opaque, "first instance masked draw");
    draw_command(second, opaque, "second instance unmasked draw");
    CHECK_MESSAGE(pixel(first, 20, 20) == 0x8000, "mask state leaked across surface instances");
    CHECK_MESSAGE(pixel(second, 20, 20) == 0x0018, "mask state leaked across surface instances");
}

TEST_CASE("Surface renders every uploaded and restored RGB555 word into unaligned buffers") {
    for (const bool restore : {false, true}) {
        CAPTURE(restore);
        Surface surface;
        const Region area = restore ? Region{0, 0, width, height} : Region{0, 0, 256, 256};
        const usize count = static_cast<usize>(area.w) * static_cast<usize>(area.h);
        std::vector<u8> bytes(count * 2);
        for (usize i = 0; i < count; ++i) {
            bytes[i * 2] = static_cast<u8>(i);
            bytes[i * 2 + 1] = static_cast<u8>(i >> 8);
        }
        if (restore) {
            REQUIRE(surface.restore(bytes));
        } else {
            REQUIRE(surface.upload(area, bytes));
        }

        const auto rendered = render_rgb555_unaligned(surface, area);
        for (usize i = 0; i < count; ++i) {
            const auto word = static_cast<u16>(i);
            const auto expected = replicated_rgba555(word);
            const auto actual = std::span(rendered).subspan(1 + i * 4, 4);
            if (std::ranges::equal(actual, expected)) continue;
            FAIL("RGB555 mismatch for " << hex(word) << " at pixel " << i << ", expected " << hex(expected[0]) << ", "
                                        << hex(expected[1]) << ", " << hex(expected[2]) << ", 255 got "
                                        << hex(actual[0]) << ", " << hex(actual[1]) << ", " << hex(actual[2]) << ", "
                                        << hex(actual[3]));
        }
    }
}

TEST_CASE("Surface unpacks a wrapped RGB24 row with an unpaired final pixel") {
    Surface surface;
    constexpr std::array<u8, 10> rgb{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    REQUIRE(surface.upload({width - 1, height - 1, 5, 1}, rgb));
    std::array<u8, 14> out{};
    out.fill(0x99);
    const View view{{-1, -1, 3, 1}, DisplayFormat::Rgb24, true};
    REQUIRE(surface.render(view, std::span(out).subspan(1, 12)));
    constexpr std::array<u8, 14> expected{0x99, 1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 0x99};
    CHECK(out == expected);
}

} // namespace
