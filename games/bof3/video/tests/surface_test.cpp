#include <bof3/video/surface.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3::video;

struct Failure {
    std::string message;
};

[[noreturn]] void fail(std::string message) {
    throw Failure{std::move(message)};
}

void require(bool condition, std::string_view message) {
    if (!condition) fail(std::string(message));
}

std::string hex(std::uint64_t value) {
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

std::uint16_t pixel(const Surface& surface, int x, int y) {
    std::array<std::uint8_t, 2> bytes{0xAA, 0xAA};
    const Region region{x, y, 1, 1};
    if (!surface.read(region, bytes))
        fail("read failed for pixel (" + std::to_string(x) + ", " + std::to_string(y) + ")");
    return static_cast<std::uint16_t>(bytes[0]) | static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[1]) << 8);
}

void expect_pixel(const Surface& surface, int x, int y, std::uint16_t expected, std::string_view message) {
    const auto actual = pixel(surface, x, y);
    if (actual == expected) return;
    fail(std::string(message) + ": pixel(" + std::to_string(x) + ", " + std::to_string(y) + ") expected " +
         hex(expected) + ", got " + hex(actual));
}

void upload_words(Surface& surface, Region region, std::span<const std::uint16_t> words, std::string_view context) {
    if (region.w <= 0 || region.h <= 0)
        fail(std::string("test setup has empty upload region: ") + std::string(context));
    const std::size_t expected = static_cast<std::size_t>(region.w) * static_cast<std::size_t>(region.h);
    if (words.size() != expected) fail(std::string(context) + ": upload word count does not match region");
    std::vector<std::uint8_t> bytes(words.size() * 2);
    for (std::size_t i = 0; i < words.size(); ++i) {
        bytes[i * 2] = static_cast<std::uint8_t>(words[i] & 0xFFu);
        bytes[i * 2 + 1] = static_cast<std::uint8_t>(words[i] >> 8u);
    }
    if (!surface.upload(region, bytes)) fail(std::string("upload failed: ") + std::string(context));
}

void upload_word(Surface& surface, Region region, std::uint16_t word, std::string_view context) {
    const std::array<std::uint16_t, 1> words{word};
    upload_words(surface, region, words, context);
}

void draw_command(Surface& surface, std::span<const std::uint32_t> words, std::string_view context) {
    const std::size_t consumed = surface.draw(words);
    if (consumed != words.size())
        fail(std::string(context) + ": draw consumed " + std::to_string(consumed) + " of " +
             std::to_string(words.size()) + " words");
}

struct Rendered {
    unsigned scale{};
    std::vector<std::uint8_t> rgba;
};

Rendered render_region(const Surface& surface, Region area) {
    if (area.w <= 0 || area.h <= 0) fail("test requested an invalid render area");
    const View view{.area = area};
    const unsigned scale = surface.scale(view.format);
    const std::size_t samples = static_cast<std::size_t>(area.w) * static_cast<std::size_t>(area.h) * scale * scale;
    std::vector<std::uint8_t> rgba(samples * 4, 0xA5);
    if (!surface.render(view, rgba))
        fail("render rejected an exact-size buffer for area " + std::to_string(area.w) + "x" + std::to_string(area.h) +
             " at scale " + std::to_string(scale));
    return {scale, std::move(rgba)};
}

std::uint32_t display_rgb(const Surface& surface, int x, int y) {
    const auto rendered = render_region(surface, Region{x, y, 1, 1});
    if (rendered.scale != 1u) fail("display read requires a 1x render");
    if (rendered.rgba.size() != 4 || rendered.rgba[3] != 0xFFu) fail("display render must produce opaque RGBA");
    return (static_cast<std::uint32_t>(rendered.rgba[0]) << 16u) |
           (static_cast<std::uint32_t>(rendered.rgba[1]) << 8u) | rendered.rgba[2];
}

void expect_display(const Surface& surface, int x, int y, std::uint32_t expected, std::string_view message) {
    const auto actual = display_rgb(surface, x, y);
    if (actual == expected) return;
    fail(std::string(message) + ": display(" + std::to_string(x) + ", " + std::to_string(y) + ") expected " +
         hex(expected) + ", got " + hex(actual));
}

std::uint32_t rgba15(std::uint32_t source) {
    const auto expand = [](std::uint32_t x) { return ((x & 31u) << 3) | ((x & 31u) >> 2); };
    return expand(source) | (expand(source >> 5) << 8) | (expand(source >> 10) << 16) |
           ((source & 0x8000u) ? 0xff000000u : 0u);
}

std::uint16_t detail_color(unsigned tint, unsigned dx, unsigned dy) {
    const unsigned r = (dx * 7u + dy + tint * 2u) & 31u;
    const unsigned g = (dy * 7u + dx + tint * 4u) & 31u;
    const unsigned b = (dx + 4u * dy + tint * 8u) & 31u;
    return static_cast<std::uint16_t>(r | (g << 5) | (b << 10));
}

std::uint8_t expanded_channel(unsigned channel) {
    return static_cast<std::uint8_t>((channel * 255u + 15u) / 31u);
}

std::array<std::uint8_t, 4> expanded_native(std::uint16_t word) {
    return {expanded_channel(word & 31u), expanded_channel((word >> 5) & 31u), expanded_channel((word >> 10) & 31u),
            0xFFu};
}

void expect_detail(const Surface& surface, int x, int y, unsigned tint, std::string_view message) {
    const auto rendered = render_region(surface, Region{x, y, 1, 1});
    if (rendered.scale != 4u)
        fail(std::string(message) + ": 4x detail render unavailable at (" + std::to_string(x) + ", " +
             std::to_string(y) + ")");
    for (unsigned dy = 0; dy < 4; ++dy) {
        for (unsigned dx = 0; dx < 4; ++dx) {
            const auto expected = expanded_native(static_cast<std::uint16_t>(detail_color(tint, dx, dy) | 0x8000u));
            const std::size_t offset = (dy * 4u + dx) * 4u;
            for (std::size_t channel = 0; channel < 4; ++channel) {
                if (rendered.rgba[offset + channel] == expected[channel]) continue;
                fail(std::string(message) + ": detail sample (" + std::to_string(dx) + ", " + std::to_string(dy) +
                     ") at (" + std::to_string(x) + ", " + std::to_string(y) + ") expected " + hex(expected[channel]) +
                     ", got " + hex(rendered.rgba[offset + channel]));
            }
        }
    }
}

void expect_flat_detail(const Surface& surface, int x, int y, std::uint16_t native, std::string_view message) {
    const auto rendered = render_region(surface, Region{x, y, 1, 1});
    if (rendered.scale != 4u)
        fail(std::string(message) + ": expected active high-resolution display at (" + std::to_string(x) + ", " +
             std::to_string(y) + ")");
    const auto expected = expanded_native(native);
    for (std::size_t sample = 0; sample < 16; ++sample) {
        const std::size_t offset = sample * 4u;
        for (std::size_t channel = 0; channel < 4; ++channel) {
            if (rendered.rgba[offset + channel] == expected[channel]) continue;
            fail(std::string(message) + ": flat sample " + std::to_string(sample) + " at (" + std::to_string(x) + ", " +
                 std::to_string(y) + ") expected " + hex(expected[channel]) + ", got " +
                 hex(rendered.rgba[offset + channel]));
        }
    }
}

struct Requests {
    int rects{};
    int polys{};
    int wrapped{};
    int high_resolves{};
    int contains_calls{};
    int contains_rejects{};
    bool reject_poly{};
};

bool resolve_texture(void* context, std::uint32_t w, std::uint32_t h, const std::uint32_t* source,
                     std::uint32_t* out) noexcept {
    auto& r = *static_cast<Requests*>(context);
    const auto fill_pixel = [&](std::uint32_t x, std::uint32_t y, std::uint32_t color) {
        for (std::uint32_t ry = 0; ry < 4; ++ry)
            for (std::uint32_t rx = 0; rx < 4; ++rx) out[(y * 4 + ry) * (w * 4) + x * 4 + rx] = color;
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
            const std::uint32_t blocks[]{0x00ff0000u, 0x0000ff00u, 0x000000ffu, 0x00ffffffu};
            for (std::uint32_t x = 0; x < 4; ++x) fill_pixel(x, 0, blocks[x]);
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

bool contains_texture(void* context, std::uint32_t w, std::uint32_t h) noexcept {
    auto& r = *static_cast<Requests*>(context);
    ++r.contains_calls;
    if (r.reject_poly && w == 64 && h == 26) {
        ++r.contains_rejects;
        return false;
    }
    return true;
}

bool detail_resolve(void* context, std::uint32_t w, std::uint32_t h, const std::uint32_t* source,
                    std::uint32_t* out) noexcept {
    auto& r = *static_cast<Requests*>(context);
    ++r.high_resolves;
    if (w != 16 || h != 16) return false;
    const auto write_detail = [&](std::uint32_t x, std::uint32_t y, unsigned tint) {
        for (unsigned dy = 0; dy < 4; ++dy) {
            for (unsigned dx = 0; dx < 4; ++dx) {
                const unsigned ps1 = static_cast<unsigned>(detail_color(tint, dx, dy)) | 0x8000u;
                out[(y * 4 + dy) * (w * 4) + x * 4 + dx] = rgba15(ps1);
            }
        }
    };
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint32_t native = source[y * w + x];
            if (native != rgba15(0x8002) && native != rgba15(0x8003)) return false;
            const unsigned tint = native == rgba15(0x8003) ? 1u : 0u;
            write_detail(x, y, tint);
        }
    }
    return true;
}

void test_basic_raster() {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);

    constexpr std::uint32_t bottom = 6u << 16;
    for (const bool flip : {false, true}) {
        const std::uint32_t x0 = flip ? 8u : 0u;
        const std::uint32_t x1 = flip ? 0u : 8u;
        const std::uint32_t ramp[]{0x3800000Au, x0, 10u, x1, 5u, bottom | x0, 5u, bottom | x1};
        draw_command(surface, ramp, "vertical gradient ramp");
        expect_pixel(surface, 1, 0, 1, "Vertical gradient has a diagonal color seam");
        expect_pixel(surface, 1, 5, 0, "Vertical gradient has a diagonal color seam");
        const auto left = pixel(surface, 1, 3);
        const auto right = pixel(surface, 6, 3);
        if (left != right)
            fail("Vertical gradient has a diagonal color seam: pixel(1,3)=" + hex(left) + " pixel(6,3)=" + hex(right));
    }

    constexpr std::uint32_t page = (8u | (1u << 5) | (2u << 7)) << 16;
    constexpr std::uint32_t row = 1u << 16;
    const std::array<std::uint16_t, 2> colors{0x8002, 0x8004};
    upload_words(surface, {512, 0, 2, 1}, colors, "texture interpolation source");
    const std::uint32_t triangle[]{0x25000000u, 0u, 0u, 6u, page | 1u, 6u * row, 0u};
    draw_command(surface, triangle, "texture interpolation triangle");
    expect_pixel(surface, 2, 1, 0x8002, "Texture interpolation missed the half-texel boundary");
    expect_pixel(surface, 3, 1, 0x8004, "Texture interpolation missed the half-texel boundary");

    for (const bool constant_v : {true, false}) {
        for (const bool masked : {true, false}) {
            for (const bool transparent : {true, false}) {
                state.page = surface.page();
                state.set_mask = false;
                state.check_mask = false;
                surface.configure(state);
                surface.clear({0, 0, 16, 16}, 8, 0, 0);
                const std::uint16_t second = transparent ? 0u : 0x8004u;
                upload_word(surface, {515, constant_v ? 0 : 3, 1, 1}, second, "folded quad second texel");
                state.page = surface.page();
                state.check_mask = masked;
                surface.configure(state);
                const std::uint32_t quad[]{0x2F000000u, 0u, 0u, 16u, page, 16u * row, 0u, 0u, constant_v ? 4u : 0x404u};
                draw_command(surface, quad, "folded quad");
                const std::uint16_t expected = transparent ? 0x8003u : 0x8005u;
                const auto actual = pixel(surface, 2, 2);
                if (actual != expected)
                    fail("Folded quad mismatch for constant_v=" + std::string(constant_v ? "true" : "false") +
                         " masked=" + std::string(masked ? "true" : "false") +
                         " transparent=" + std::string(transparent ? "true" : "false") + " expected " + hex(expected) +
                         " got " + hex(actual));
            }
        }
    }

    state.page = 0;
    state.check_mask = false;
    state.set_mask = false;
    state.flip_x = false;
    state.flip_y = false;
    state.dither = false;
    surface.configure(state);
}

void test_replacement_cache_and_bindings() {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);

    Requests requests;
    std::array<std::uint16_t, 16> palette{};
    palette.fill(0x8000);
    upload_words(surface, {0, 256, 16, 1}, palette, "polygon palette");
    std::array<std::uint16_t, 16 * 26> polygon_words{};
    polygon_words.fill(0x1111);
    upload_words(surface, {514, 5, 16, 26}, polygon_words, "polygon texels");

    const std::uint32_t polygon[]{
        0x25000000u,     0u, (0x4000u << 16) | (5u << 8) | 10u, 16u, (8u << 16) | (5u << 8) | 70u, 8u << 16,
        (30u << 8) | 10u};
    TextureSource source1{&requests, resolve_texture, contains_texture, 1, false};
    surface.bind(source1);
    require(surface.bound(), "bind did not mark the surface bound");

    requests.reject_poly = true;
    draw_command(surface, polygon, "rejected polygon");
    if (requests.polys != 0 || requests.contains_rejects != 1)
        fail("Polygon preflight did not run before replacement: polys=" + std::to_string(requests.polys) +
             " contains_rejects=" + std::to_string(requests.contains_rejects));
    requests.reject_poly = false;
    draw_command(surface, polygon, "polygon first draw");
    draw_command(surface, polygon, "polygon cached draw");
    if (requests.polys != 1)
        fail("Non-page polygon key or cache failed: expected 1 polygon resolve, got " + std::to_string(requests.polys));
    expect_pixel(surface, 2, 1, 0xFFFF, "Non-page polygon key or cache failed");

    state.page = 8;
    surface.configure(state);
    const std::uint16_t rect_palette[]{0x8001, 0x8002, 0x8003, 0x8004};
    upload_words(surface, {0, 256, 4, 1}, rect_palette, "rectangle palette");
    upload_word(surface, {512, 0, 1, 1}, 0x3210, "rectangle indices");
    const std::uint32_t rect[]{0x65000000u, 0u, 0x4000u << 16, (1u << 16) | 4u};
    draw_command(surface, rect, "palette invalidation first rect");
    draw_command(surface, rect, "palette invalidation cached rect");
    if (requests.rects != 1)
        fail("Replacement missed palette or repeated a cached resolve: expected 1 rectangle resolve, got " +
             std::to_string(requests.rects));
    expect_pixel(surface, 1, 0, 0xFFFF, "Replacement missed palette or repeated a cached resolve");

    const std::uint16_t changed_palette[]{0x8001, 0x8005, 0x8003, 0x8004};
    upload_words(surface, {0, 256, 4, 1}, changed_palette, "changed rectangle palette");
    draw_command(surface, rect, "changed palette rect");
    draw_command(surface, rect, "changed palette cached rect");
    if (requests.rects != 2)
        fail("Palette upload left a stale replacement or repeated miss: expected 2 rectangle resolves, got " +
             std::to_string(requests.rects));
    expect_pixel(surface, 1, 0, 0xFC00, "Palette upload left a stale replacement or repeated miss");

    state.page = 8;
    state.flip_x = true;
    surface.configure(state);
    const std::uint16_t flipped_palette[]{0x8000, 0x8011, 0x8012, 0x8013, 0x8014, 0x8000, 0x8000, 0x8000};
    const std::uint16_t flipped_words[]{0x3210, 0x7654};
    upload_words(surface, {0, 256, 8, 1}, flipped_palette, "flipped palette");
    upload_words(surface, {512, 0, 2, 1}, flipped_words, "flipped texels");
    const std::uint32_t flipped[]{0x65000000u, 0u, (0x4000u << 16) | 3u, (1u << 16) | 4u};
    draw_command(surface, flipped, "flipped rectangle");
    if (requests.rects != 3)
        fail("Flipped rectangle partially replaced the wrong texels: expected 3 rectangle resolves, got " +
             std::to_string(requests.rects));
    expect_pixel(surface, 0, 0, 0xFFFF, "Flipped rectangle partially replaced the wrong texels");
    expect_pixel(surface, 1, 0, 0x801F, "Flipped rectangle partially replaced the wrong texels");
    expect_pixel(surface, 2, 0, 0x83E0, "Flipped rectangle partially replaced the wrong texels");
    expect_pixel(surface, 3, 0, 0xFC00, "Flipped rectangle partially replaced the wrong texels");

    state.page = 0;
    state.flip_x = false;
    surface.configure(state);
    const std::uint16_t wrap_palette[]{0x8003, 0x8002};
    upload_words(surface, {0, 256, 2, 1}, wrap_palette, "wrapped palette");
    std::array<std::uint16_t, 4 * 16> wrap_low{};
    std::array<std::uint16_t, 4 * 16> wrap_high{};
    wrap_high.fill(0x1111);
    upload_words(surface, {512, 0, 4, 16}, wrap_low, "wrapped low texels");
    upload_words(surface, {572, 0, 4, 16}, wrap_high, "wrapped high texels");
    const std::uint32_t sprite[]{0x2D000000u, 0u,        (0x4000u << 16) | 240u, 16u,
                                 8u << 16,    16u << 16, (16u << 8) | 240u,      (16u << 16) | 16u,
                                 16u << 8};
    draw_command(surface, sprite, "wrapped sprite");
    if (requests.wrapped != 1)
        fail("Wrapped sprite UV did not request or render the 16x16 key: expected 1 resolve, got " +
             std::to_string(requests.wrapped));
    expect_pixel(surface, 0, 0, 0xFFFF, "Wrapped sprite UV did not request or render the 16x16 key");
    expect_pixel(surface, 15, 15, 0xFFFF, "Wrapped sprite UV did not request or render the 16x16 key");

    surface.unbind();
    require(!surface.bound(), "unbind did not clear the bound state");
    surface.bind(source1);
    draw_command(surface, sprite, "stable generation sprite");
    if (requests.wrapped != 1)
        fail("Stable pack generation missed the sprite cache: expected 1 resolve, got " +
             std::to_string(requests.wrapped));

    TextureSource source2{&requests, resolve_texture, contains_texture, 2, false};
    surface.bind(source2);
    draw_command(surface, sprite, "reloaded generation sprite");
    if (requests.wrapped != 2)
        fail("Pack reload reused a stale sprite: expected 2 resolves, got " + std::to_string(requests.wrapped));

    Requests other;
    source2.context = &other;
    surface.bind(source2);
    draw_command(surface, sprite, "second pack with the same generation");
    require(other.wrapped == 1, "cache crossed texture sources");

    surface.unbind();
    draw_command(surface, sprite, "unbound sprite");
    if (requests.wrapped != 2)
        fail("Replacement survived unbinding: unexpected extra resolve count " + std::to_string(requests.wrapped));
    expect_pixel(surface, 0, 0, 0x8002, "Replacement survived unbinding");
    // Without a replacement the original U interpolates from 240 to 0.
    // The right edge samples the low words at page 8, palette entry 0.
    expect_pixel(surface, 15, 15, 0x8003, "Unbound sprite lost the native UV gradient");
}

void test_high_resolution_details() {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);

    const std::uint16_t wrap_palette[]{0x8003, 0x8002};
    upload_words(surface, {0, 256, 2, 1}, wrap_palette, "high-resolution palette");
    std::array<std::uint16_t, 4 * 16> wrap_low{};
    std::array<std::uint16_t, 4 * 16> wrap_high{};
    wrap_high.fill(0x1111);
    upload_words(surface, {512, 0, 4, 16}, wrap_low, "high-resolution low texels");
    upload_words(surface, {572, 0, 4, 16}, wrap_high, "high-resolution high texels");
    const std::uint32_t sprite[]{0x2D000000u, 0u,        (0x4000u << 16) | 240u, 16u,
                                 8u << 16,    16u << 16, (16u << 8) | 240u,      (16u << 16) | 16u,
                                 16u << 8};

    Requests requests;
    TextureSource source3{&requests, detail_resolve, contains_texture, 3, true};
    surface.bind(source3);
    draw_command(surface, sprite, "high-resolution sprite");
    if (requests.high_resolves != 1)
        fail("High-resolution sprite lost native readback or detail: expected 1 detail resolve, got " +
             std::to_string(requests.high_resolves));
    expect_pixel(surface, 0, 0, 0x8002, "High-resolution sprite lost native readback or detail");
    expect_detail(surface, 0, 0, 0, "High-resolution sprite lost native readback or detail");

    const std::uint16_t detail_palette[]{0x8000, 0x8003};
    upload_words(surface, {16, 256, 2, 1}, detail_palette, "overlap detail palette");
    std::array<std::uint16_t, 4 * 16> detail_words{};
    detail_words.fill(0x1111);
    upload_words(surface, {636, 0, 4, 16}, detail_words, "overlap detail texels");
    const std::uint32_t overlap_sprite[]{0x2D000000u,       (8u << 16) | 8u,   (0x4001u << 16) | 240u,
                                         (8u << 16) | 24u,  9u << 16,          (24u << 16) | 8u,
                                         (16u << 8) | 240u, (24u << 16) | 24u, 16u << 8};
    draw_command(surface, overlap_sprite, "overlapping high-resolution sprite");
    if (requests.high_resolves != 2)
        fail("High-resolution overlap kept the covered detail: expected 2 detail resolves, got " +
             std::to_string(requests.high_resolves));
    expect_pixel(surface, 8, 8, 0x8003, "High-resolution overlap kept the covered detail");
    expect_detail(surface, 8, 8, 1, "High-resolution overlap kept the covered detail");
    expect_detail(surface, 0, 0, 0, "High-resolution overlap kept the covered detail");

    TextureSource source4{&requests, detail_resolve, contains_texture, 4, true};
    surface.bind(source4);
    expect_flat_detail(surface, 0, 0, 0x8002, "Generation reload kept stale detail active");

    draw_command(surface, sprite, "reloaded high-resolution sprite");
    if (requests.high_resolves != 3)
        fail("Generation reload reused the cached replacement: expected 3 detail resolves, got " +
             std::to_string(requests.high_resolves));
    expect_pixel(surface, 0, 0, 0x8002, "Generation reload reused the cached replacement");
    expect_detail(surface, 0, 0, 0, "Generation reload reused the cached replacement");

    surface.bind({.high_resolution = true});
    expect_flat_detail(surface, 0, 0, 0x8002, "Unversioned source retained another pack's display");
    surface.bind(source4);
    draw_command(surface, sprite, "rebind after unversioned source");
    require(requests.high_resolves == 4, "unversioned bind failed to invalidate cached pixels");

    surface.clear({0, 0, 16, 16}, 0, 0, 0);
    expect_pixel(surface, 0, 0, 0, "Clear left stale high-resolution detail");
    expect_flat_detail(surface, 0, 0, 0, "Clear left stale high-resolution detail");

    surface.bind({});
    if (surface.scale() != 1u || surface.scale(DisplayFormat::Rgb24) != 1u)
        fail("Disabled high-resolution detail was not released: scale()=" + std::to_string(surface.scale()) +
             " scale(DisplayFormat::Rgb24)=" + std::to_string(surface.scale(DisplayFormat::Rgb24)));
    const auto rendered = render_region(surface, Region{0, 0, 1, 1});
    const std::array<std::uint8_t, 4> black{0, 0, 0, 0xFF};
    if (rendered.scale != 1u || rendered.rgba != std::vector<std::uint8_t>(black.begin(), black.end()))
        fail("Disabled high-resolution detail was not released: 1x render did not use native pixels");
}

void test_display_precision() {
    Surface surface;
    DrawState state = base_draw_state();
    state.page = 0;
    state.set_mask = false;
    state.check_mask = false;
    surface.configure(state);

    state.page = 1u << 5;
    surface.configure(state);
    surface.clear({0, 0, 8, 8}, 80, 80, 80);
    const std::uint32_t add_rect[]{0x6A505050u, 0u};
    draw_command(surface, add_rect, "hardware blend add rect");
    expect_pixel(surface, 0, 0, 0x5294, "Hardware blend changed native readback or display precision");
    expect_display(surface, 0, 0, 0xA4A4A4, "Hardware blend changed native readback or display precision");
    surface.move({0, 0, 1, 1}, 4, 0);
    expect_pixel(surface, 4, 0, 0x5294, "MoveImage lost display precision or native pixels");
    expect_display(surface, 4, 0, 0xA4A4A4, "MoveImage lost display precision or native pixels");

    state.page = 2u << 5;
    surface.configure(state);
    surface.clear({0, 0, 8, 8}, 24, 24, 24);
    const std::uint32_t sub_rect[]{0x6A080808u, 0u};
    draw_command(surface, sub_rect, "hardware blend subtract rect");
    expect_pixel(surface, 0, 0, 0x0842, "Hardware subtract used 5-bit display math");
    expect_display(surface, 0, 0, 0x111111, "Hardware subtract used 5-bit display math");

    state.page = 3u << 5;
    surface.configure(state);
    surface.clear({0, 0, 8, 8}, 80, 80, 80);
    draw_command(surface, add_rect, "hardware blend quarter-add rect");
    expect_pixel(surface, 0, 0, 0x318C, "Hardware quarter-add used 5-bit display math");
    expect_display(surface, 0, 0, 0x626262, "Hardware quarter-add used 5-bit display math");

    state.page = 0;
    surface.configure(state);
    surface.clear({0, 0, 8, 8}, 80, 80, 80);
    draw_command(surface, add_rect, "software average blend rect");
    expect_pixel(surface, 0, 0, 0x294A, "Software average blend stopped using 5-bit math");
    expect_display(surface, 0, 0, 0x525252, "Software average blend stopped using 5-bit math");

    state.page = 0;
    surface.configure(state);
    upload_word(surface, {0, 0, 1, 1}, 0x0018, "bit-replicated load word");
    expect_pixel(surface, 0, 0, 0x0018, "LoadImage did not preserve bit-replicated display color");
    expect_display(surface, 0, 0, 0xC60000, "LoadImage did not preserve bit-replicated display color");
    surface.move({0, 0, 1, 1}, 6, 0);
    expect_pixel(surface, 6, 0, 0x0018, "MoveImage did not copy bit-replicated display color");
    expect_display(surface, 6, 0, 0xC60000, "MoveImage did not copy bit-replicated display color");

    state.page = 1u << 5;
    surface.configure(state);
    const std::uint32_t add_20[]{0x6A505050u, (20u << 16) | 20u};
    surface.clear({20, 20, 1, 1}, 80, 80, 80);
    draw_command(surface, add_20, "chained hardware add first");
    draw_command(surface, add_20, "chained hardware add second");
    expect_pixel(surface, 20, 20, 0x7BDE, "Chained hardware add lost custom display state");
    expect_display(surface, 20, 20, 0xF6F6F6, "Chained hardware add lost custom display state");
    surface.bind({.high_resolution = true});
    const auto enlarged = render_region(surface, {20, 20, 1, 1});
    for (std::size_t i = 0; i < enlarged.rgba.size(); ++i)
        require(enlarged.rgba[i] == (i % 4 == 3 ? 255 : 246), "unmodified 4x sample changed display precision");
    surface.bind({});

    upload_word(surface, {21, 20, 1, 1}, 0x0018, "lazy add target");
    const std::uint32_t add_21[]{0x6A505050u, (20u << 16) | 21u};
    draw_command(surface, add_21, "hardware add over bit-replicated pixel");
    expect_pixel(surface, 21, 20, 0x295F, "Hardware add did not widen the bit-replicated display pixel");
    expect_display(surface, 21, 20, 0xFF5252, "Hardware add did not widen the bit-replicated display pixel");

    upload_word(surface, {22, 20, 1, 1}, 0x0018, "opaque rect target");
    state.page = 0;
    surface.configure(state);
    const std::uint32_t opaque_rect[]{0x600000C7u, (20u << 16) | 22u, (1u << 16) | 1u};
    draw_command(surface, opaque_rect, "opaque rect normalized display");
    expect_pixel(surface, 22, 20, 0x0018, "Opaque draw did not return the pixel to normalized display");
    expect_display(surface, 22, 20, 0xC50000, "Opaque draw did not return the pixel to normalized display");

    state.page = 1u << 5;
    surface.configure(state);
    upload_word(surface, {23, 20, 1, 1}, 0x8018, "masked bit-replicated load");
    expect_pixel(surface, 23, 20, 0x8018, "Masked pixel did not keep its bit-replicated display");
    expect_display(surface, 23, 20, 0xC60000, "Masked pixel did not keep its bit-replicated display");
    state.check_mask = true;
    surface.configure(state);
    const std::uint32_t masked_add[]{0x6A505050u, (20u << 16) | 23u};
    draw_command(surface, masked_add, "masked skip add");
    expect_pixel(surface, 23, 20, 0x8018, "Mask-skipped pixel changed display state");
    expect_display(surface, 23, 20, 0xC60000, "Mask-skipped pixel changed display state");
    state.check_mask = false;
    surface.configure(state);

    const std::uint16_t skip_palette[]{0x0000, 0x8002, 0x8003, 0x8004};
    upload_words(surface, {0, 256, 4, 1}, skip_palette, "transparent skip palette");
    upload_word(surface, {512, 0, 1, 1}, 0x3210, "transparent skip indices");
    surface.clear({24, 20, 4, 1}, 80, 80, 80);
    upload_word(surface, {24, 20, 1, 1}, 0x0018, "transparent skip target");
    state.page = 8u | (1u << 5);
    surface.configure(state);
    const std::uint32_t skip_rect[]{0x67000000u, (20u << 16) | 24u, 0x4000u << 16, (1u << 16) | 4u};
    draw_command(surface, skip_rect, "transparent skip rect");
    expect_pixel(surface, 24, 20, 0x0018, "Transparent texel changed skipped display state or raw blend");
    expect_display(surface, 24, 20, 0xC60000, "Transparent texel changed skipped display state or raw blend");
    expect_pixel(surface, 25, 20, 0xA94C, "Transparent texel changed skipped display state or raw blend");
    expect_display(surface, 25, 20, 0x625252, "Transparent texel changed skipped display state or raw blend");
    state.page = 0;
    surface.configure(state);

    TextureSource detail_source{};
    detail_source.resolve = [](void*, std::uint32_t, std::uint32_t, const std::uint32_t*, std::uint32_t*) noexcept {
        return false;
    };
    detail_source.contains = [](void*, std::uint32_t, std::uint32_t) noexcept { return true; };
    detail_source.generation = 5;
    detail_source.high_resolution = true;
    surface.bind(detail_source);
    require(surface.bound(), "high-resolution display shadow bind failed");
    surface.clear({20, 21, 2, 1}, 199, 0, 0);
    upload_word(surface, {20, 21, 1, 1}, 0x0018, "detail display shadow target");
    state.page = 1u << 5;
    surface.configure(state);
    const std::uint32_t detail_add[]{0x6A505050u, (21u << 16) | 20u};
    draw_command(surface, detail_add, "detail display shadow add");
    state.page = 0;
    surface.configure(state);
    surface.bind({});
    expect_pixel(surface, 20, 21, 0x295F, "High-resolution display shadow lost lazy mode state");
    expect_display(surface, 20, 21, 0xFF5252, "High-resolution display shadow lost lazy mode state");
    expect_pixel(surface, 21, 21, 0x0018, "High-resolution display shadow lost lazy mode state");
    expect_display(surface, 21, 21, 0xC50000, "High-resolution display shadow lost lazy mode state");

    upload_word(surface, {30, 20, 1, 1}, 0x0018, "snapshot display target");
    std::vector<std::uint8_t> snapshot(native_bytes);
    if (!surface.read({0, 0, width, height}, snapshot)) fail("CaptureSnapshot failed for display mode check");
    surface.clear({30, 20, 1, 1}, 0, 0, 0);
    expect_pixel(surface, 30, 20, 0, "Clear did not return display to normalized native");
    expect_display(surface, 30, 20, 0, "Clear did not return display to normalized native");
    if (!surface.restore(snapshot)) fail("RestoreSnapshot did not restore bit-replicated display mode: restore failed");
    expect_pixel(surface, 30, 20, 0x0018, "RestoreSnapshot did not restore bit-replicated display mode");
    expect_display(surface, 30, 20, 0xC60000, "RestoreSnapshot did not restore bit-replicated display mode");
}

void test_malformed_payloads() {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);

    const Region region{0, 0, 2, 1};
    const std::array<std::uint8_t, 4> valid{0x02, 0x80, 0x04, 0x80};
    require(surface.upload(region, valid), "malformed payload setup: valid upload failed");
    std::array<std::uint8_t, 4> readback{};
    require(surface.read(region, readback), "malformed payload setup: valid read failed");
    require(readback == valid, "little-endian readback mismatch for valid payload");

    const std::array<std::uint8_t, 3> short_upload{0x11, 0x22, 0x33};
    const std::array<std::uint8_t, 5> long_upload{0x11, 0x22, 0x33, 0x44, 0x55};
    require(!surface.upload(region, short_upload), "upload accepted a short payload");
    require(!surface.upload(region, long_upload), "upload accepted an oversized payload");
    require(!surface.upload(region, std::span<const std::uint8_t>{}), "upload accepted an empty payload");
    std::array<std::uint8_t, 4> unchanged{};
    require(surface.read(region, unchanged), "read failed after rejected uploads");
    require(unchanged == valid, "rejected upload modified native pixels");

    std::array<std::uint8_t, 3> short_read{0xAA, 0xAA, 0xAA};
    std::array<std::uint8_t, 5> long_read{0xAA, 0xAA, 0xAA, 0xAA, 0xAA};
    require(!surface.read(region, short_read), "read accepted a short buffer");
    require(!surface.read(region, long_read), "read accepted an oversized buffer");
    require(!surface.read(region, std::span<std::uint8_t>{}), "read accepted an empty buffer");

    std::vector<std::uint8_t> snapshot(native_bytes);
    require(surface.read({0, 0, width, height}, snapshot), "read rejected the full native payload");
    std::vector<std::uint8_t> too_small(native_bytes - 2, 0);
    std::vector<std::uint8_t> too_large(native_bytes + 2, 0);
    surface.clear({0, 0, 1, 1}, 255, 255, 255);
    expect_pixel(surface, 0, 0, 0x7FFF, "malformed restore setup did not change the sentinel pixel");
    require(!surface.restore(too_small), "restore accepted a short payload");
    require(!surface.restore(too_large), "restore accepted an oversized payload");
    require(!surface.restore(std::span<const std::uint8_t>{}), "restore accepted an empty payload");
    expect_pixel(surface, 0, 0, 0x7FFF, "rejected restore modified native pixels");
    require(surface.restore(snapshot), "restore rejected the full native payload");
    expect_pixel(surface, 0, 0, 0x8002, "valid restore did not recover native pixels");
}

void test_render_sizes_and_repeat() {
    Surface surface;
    DrawState state = base_draw_state();
    surface.configure(state);
    surface.clear({0, 0, 4, 4}, 200, 100, 50);

    View view;
    view.area = {0, 0, 4, 4};
    view.enabled = true;
    view.format = DisplayFormat::Rgb555;
    require(surface.scale() == 1u && surface.scale(DisplayFormat::Rgb24) == 1u,
            "fresh surface scale must be 1 for both color modes");
    const std::size_t normal_size = 4u * 4u * 4u;
    std::vector<std::uint8_t> first(normal_size);
    std::vector<std::uint8_t> second(normal_size);
    require(surface.render(view, first), "render rejected the exact 1x buffer");
    require(surface.render(view, second), "repeated render rejected the exact 1x buffer");
    require(first == second, "repeated render produced different bytes");
    std::vector<std::uint8_t> undersized(normal_size - 1);
    std::vector<std::uint8_t> oversized(normal_size + 1);
    require(!surface.render(view, undersized), "render accepted an undersized 1x buffer");
    require(!surface.render(view, oversized), "render accepted an oversized 1x buffer");
    require(!surface.render(view, std::span<std::uint8_t>{}), "render accepted an empty buffer");

    TextureSource source{};
    source.resolve = [](void*, std::uint32_t, std::uint32_t, const std::uint32_t*, std::uint32_t*) noexcept {
        return false;
    };
    source.contains = [](void*, std::uint32_t, std::uint32_t) noexcept { return true; };
    source.generation = 1;
    source.high_resolution = true;
    surface.bind(source);
    require(surface.bound(), "high-resolution bind failed");
    require(surface.scale() == 4u, "high-resolution bind did not select 4x detail scale");
    require(surface.scale(DisplayFormat::Rgb24) == 1u, "rgb24 ignored the high-resolution detail scale");

    View detail_view;
    detail_view.area = {0, 0, 2, 2};
    detail_view.enabled = true;
    detail_view.format = DisplayFormat::Rgb555;
    const std::size_t detail_size = 2u * 2u * 4u * 4u * 4u;
    std::vector<std::uint8_t> detail_first(detail_size);
    std::vector<std::uint8_t> detail_second(detail_size);
    require(surface.render(detail_view, detail_first), "render rejected the exact 4x detail buffer");
    require(surface.render(detail_view, detail_second), "repeated render rejected the exact 4x detail buffer");
    require(detail_first == detail_second, "repeated 4x detail render produced different bytes");
    std::vector<std::uint8_t> detail_undersized(detail_size - 1);
    std::vector<std::uint8_t> detail_oversized(detail_size + 1);
    require(!surface.render(detail_view, detail_undersized), "render accepted an undersized 4x buffer");
    require(!surface.render(detail_view, detail_oversized), "render accepted an oversized 4x buffer");

    View rgb24_view = detail_view;
    rgb24_view.format = DisplayFormat::Rgb24;
    const std::size_t rgb24_size = 2u * 2u * 4u;
    std::vector<std::uint8_t> rgb24_first(rgb24_size);
    std::vector<std::uint8_t> rgb24_second(rgb24_size);
    require(surface.render(rgb24_view, rgb24_first), "render rejected the exact rgb24 buffer");
    require(surface.render(rgb24_view, rgb24_second), "repeated render rejected the exact rgb24 buffer");
    require(rgb24_first == rgb24_second, "repeated rgb24 render produced different bytes");
    std::vector<std::uint8_t> rgb24_undersized(rgb24_size - 1);
    std::vector<std::uint8_t> rgb24_oversized(rgb24_size + 1);
    require(!surface.render(rgb24_view, rgb24_undersized), "render accepted an undersized rgb24 buffer");
    require(!surface.render(rgb24_view, rgb24_oversized), "render accepted an oversized rgb24 buffer");

    surface.unbind();
    require(!surface.bound(), "unbind did not clear the bound state");
    require(surface.scale() == 4u, "unbind discarded detail before deferred presentation");
    require(surface.render(detail_view, detail_second) && detail_first == detail_second,
            "unbind changed the pending display");
    surface.bind({});
    require(surface.scale() == 1u, "empty bindings did not disable high-resolution detail");
}

void test_packet_boundaries() {
    Surface surface;
    const std::uint32_t register_write[]{0xe00000ff, 0, 0x10001};
    require(!surface.draw(register_write), "non-primitive command reached triangle setup");
    const std::uint32_t truncated_sprite[]{0x65000000, 0, 0};
    require(!surface.draw(truncated_sprite), "rectangle missing its dimensions was consumed");
    const std::uint32_t truncated_line[]{0x480000ff, 0, 1, 2, 0x6800ff00, 3};
    require(!surface.draw(truncated_line), "missing line terminator consumed the next draw");
    expect_pixel(surface, 0, 0, 0, "invalid command changed the display");
    constexpr std::array<std::uint32_t, 7> commands{0x480000ff, 0, 1, 2, 0x55555555, 0x6800ff00, 3};
    require(surface.draw(commands) == 5, "line consumed an extra primitive");
    require(surface.draw(std::span(commands).subspan(5)) == 2, "tile following line could not be decoded");
    expect_pixel(surface, 0, 0, 0x001f, "valid polyline failed");
    expect_pixel(surface, 3, 0, 0x03e0, "tile following polyline failed");
}

void test_wrapped_page() {
    Surface surface;
    surface.configure({.page = 0x10f});
    upload_word(surface, {1023, 0, 1, 1}, 0x8001, "end of direct texture row");
    upload_word(surface, {0, 0, 1, 1}, 0x8002, "start of direct texture row");
    unsigned calls{};
    const auto resolve = [](void* context, std::uint32_t w, std::uint32_t h, const std::uint32_t* input,
                            std::uint32_t* out) noexcept {
        ++*static_cast<unsigned*>(context);
        if (w != 2 || h != 1 || input[0] != rgba15(0x8001) || input[1] != rgba15(0x8002)) return false;
        std::fill_n(out, 32, 0xff00ff00u);
        return true;
    };
    surface.bind({&calls, resolve, nullptr, 1, false});
    const std::uint32_t sprite[]{0x65000000, 0x10000, 63, 0x10002};
    draw_command(surface, sprite, "right edge page");
    draw_command(surface, sprite, "cached right edge page");
    require(calls == 1, "right edge page missed the cache");
    expect_pixel(surface, 1, 1, 0x83e0, "wrapped sample failed to pick up replacement");
    upload_word(surface, {0, 0, 1, 1}, 0x8003, "modified wrapped word");
    draw_command(surface, sprite, "wrapped invalidation");
    require(calls == 2, "wrapped word did not invalidate replacement");
    expect_pixel(surface, 1, 1, 0x8003, "wrapped lookup did not fall back to source");
}

void test_instance_identity() {
    Surface first;
    Surface second;
    DrawState first_state = base_draw_state();
    DrawState second_state = base_draw_state();
    first.configure(first_state);
    second.configure(second_state);
    require(first.page() == 0 && second.page() == 0, "fresh surfaces must start on texture page 0");

    first.clear({0, 0, 16, 16}, 255, 0, 0);
    second.clear({0, 0, 16, 16}, 0, 0, 255);
    expect_pixel(first, 0, 0, 0x001F, "clear state leaked across surface instances");
    expect_pixel(second, 0, 0, 0x7C00, "clear state leaked across surface instances");

    upload_word(first, {10, 10, 1, 1}, 0x8002, "first instance upload");
    upload_word(second, {10, 10, 1, 1}, 0x8004, "second instance upload");
    expect_pixel(first, 10, 10, 0x8002, "upload state leaked across surface instances");
    expect_pixel(second, 10, 10, 0x8004, "upload state leaked across surface instances");
    first.move({10, 10, 1, 1}, 12, 10);
    expect_pixel(first, 12, 10, 0x8002, "move did not update the first instance");
    expect_pixel(second, 12, 10, 0x7C00, "move state leaked across surface instances");

    first_state.page = 0x128;
    first.configure(first_state);
    require(first.page() == 0x128, "configure did not update the first texture page");
    require(second.page() == 0, "texture page leaked across surface instances");

    TextureSource source{};
    source.resolve = [](void*, std::uint32_t, std::uint32_t, const std::uint32_t*, std::uint32_t*) noexcept {
        return false;
    };
    source.contains = [](void*, std::uint32_t, std::uint32_t) noexcept { return true; };
    source.generation = 1;
    source.high_resolution = true;
    first.bind(source);
    require(first.bound() && !second.bound(), "texture binding leaked across surface instances");
    require(first.scale() == 4u && second.scale() == 1u,
            "high-resolution detail state leaked across surface instances");
    first.unbind();
    require(!first.bound() && second.scale() == 1u, "unbind leaked across surface instances");

    upload_word(first, {20, 20, 1, 1}, 0x8000, "first instance mask pixel");
    upload_word(second, {20, 20, 1, 1}, 0x8000, "second instance mask pixel");
    first_state = base_draw_state();
    first_state.check_mask = true;
    first.configure(first_state);
    second_state = base_draw_state();
    second_state.check_mask = false;
    second.configure(second_state);
    const std::uint32_t opaque[]{0x600000C7u, (20u << 16) | 20u, (1u << 16) | 1u};
    draw_command(first, opaque, "first instance masked draw");
    draw_command(second, opaque, "second instance unmasked draw");
    expect_pixel(first, 20, 20, 0x8000, "mask state leaked across surface instances");
    expect_pixel(second, 20, 20, 0x0018, "mask state leaked across surface instances");
}

} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    constexpr Test tests[]{
        {"basic raster and masks", test_basic_raster},
        {"replacement cache and bindings", test_replacement_cache_and_bindings},
        {"high-resolution details", test_high_resolution_details},
        {"display precision and snapshot", test_display_precision},
        {"malformed payloads", test_malformed_payloads},
        {"render sizes and repetition", test_render_sizes_and_repeat},
        {"two-instance identity", test_instance_identity},
        {"packet boundaries", test_packet_boundaries},
        {"wrapped texture page", test_wrapped_page},
    };

    int failures = 0;
    for (const auto& test : tests) {
        try {
            test.run();
            std::cout << "[PASS] " << test.name << '\n';
        } catch (const Failure& failure) {
            ++failures;
            std::cerr << "[FAIL] " << test.name << ": " << failure.message << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "[FAIL] " << test.name << ": unexpected exception: " << error.what() << '\n';
        }
    }
    if (failures != 0) std::cerr << failures << " surface test(s) failed\n";
    return failures == 0 ? 0 : 1;
}
