#include "software.inc"

#include <array>
#include <cstdint>
#include <iostream>
#include <memory>

namespace {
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
} // namespace

bool verify_raster() {
    auto video = std::make_unique<frontend::SoftwareVideo>();
    video->SetAreaStart(0, 0);
    video->SetAreaEnd(319, 239);
    const auto pixel = [&](std::int16_t x, std::int16_t y) {
        std::uint32_t pair{};
        video->StoreImage({x, y, 2, 1}, &pair);
        return pair & 65535u;
    };

    // A vertical ramp from 10 to 5 crosses the 7.5 red boundary at
    // mid-height. The diagonal must not change its rounded color.
    constexpr unsigned bottom = 6u << 16;
    for (const bool flip : {false, true}) {
        const unsigned x0 = flip ? 8 : 0;
        const unsigned x1 = flip ? 0 : 8;
        const unsigned ramp[]{0x3800000a, x0, 10, x1, 5, bottom | x0, 5, bottom | x1};
        video->PushPrim(ramp, std::size(ramp));
        if (pixel(1, 0) != 1 || pixel(1, 5) != 0 || pixel(1, 3) != pixel(6, 3)) {
            std::cerr << "Vertical gradient has a diagonal color seam\n";
            return false;
        }
    }

    // Page 8 is a direct-color texture outside the drawing area. A horizontal
    // gradient of 1/6 reaches the texel boundary at the third column.
    constexpr unsigned page = (8u | (1u << 5) | (2u << 7)) << 16;
    constexpr unsigned row = 1u << 16;
    constexpr unsigned colors = 0x80048002;
    video->LoadImage({512, 0, 2, 1}, &colors);
    constexpr unsigned triangle[]{0x25000000, 0, 0, 6, page | 1, 6 * row, 0};
    video->PushPrim(triangle, std::size(triangle));
    if (pixel(2, 1) != 0x8002 || pixel(3, 1) != 0x8004) {
        std::cerr << "Texture interpolation missed the half-texel boundary\n";
        return false;
    }

    // Both triangles cover (2,2). Each must add to the same original red
    // value. A discarded second texel leaves the first result in place.
    for (const bool constant_v : {true, false}) {
        for (const bool masked : {true, false}) {
            for (const bool transparent : {true, false}) {
                video->SetMask(0, 0);
                video->ClearImage({0, 0, 16, 16}, 8, 0, 0);
                const unsigned second = transparent ? 0u : 0x8004u;
                video->LoadImage({515, static_cast<std::int16_t>(constant_v ? 0 : 3), 1, 1}, &second);
                video->SetMask(0, masked);
                const unsigned quad[]{0x2f000000, 0, 0, 16, page, 16 * row, 0, 0, constant_v ? 4u : 0x404u};
                video->PushPrim(quad, std::size(quad));
                if (pixel(2, 2) != (transparent ? 0x8003u : 0x8005u)) {
                    std::cerr << "Folded quad mismatch for constant_v=" << constant_v << " masked=" << masked
                              << " transparent=" << transparent << '\n';
                    return false;
                }
            }
        }
    }
    video->SetMask(0, 0);
    video->SetTexpageMode({});

    struct Requests {
        int rects{};
        int polys{};
        int wrapped{};
        int high_resolves{};
        int contains_calls{};
        int contains_rejects{};
        bool reject_poly{};
    } requests;
    const auto resolve = [](void* context, unsigned w, unsigned h, const unsigned* source, unsigned* out) noexcept {
        auto& r = *static_cast<Requests*>(context);
        const auto fill_pixel = [&](unsigned x, unsigned y, unsigned color) {
            for (unsigned ry = 0; ry < 4; ++ry)
                for (unsigned rx = 0; rx < 4; ++rx) out[(y * 4 + ry) * (w * 4) + x * 4 + rx] = color;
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
                const unsigned blocks[]{0x00ff0000u, 0x0000ff00u, 0x000000ffu, 0x00ffffffu};
                for (unsigned x = 0; x < 4; ++x) fill_pixel(x, 0, blocks[x]);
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
    };
    const auto contains = [](void* context, std::uint32_t w, std::uint32_t h) noexcept {
        auto& r = *static_cast<Requests*>(context);
        ++r.contains_calls;
        if (r.reject_poly && w == 64 && h == 26) {
            ++r.contains_rejects;
            return false;
        }
        return true;
    };
    const auto detail_resolve = [](void* context, unsigned w, unsigned h, const unsigned* source,
                                   unsigned* out) noexcept {
        auto& r = *static_cast<Requests*>(context);
        ++r.high_resolves;
        if (w != 16 || h != 16) return false;
        for (unsigned y = 0; y < h; ++y) {
            for (unsigned x = 0; x < w; ++x) {
                const unsigned native = source[y * w + x];
                if (native != rgba15(0x8002) && native != rgba15(0x8003)) return false;
                const unsigned tint = native == rgba15(0x8003) ? 1u : 0u;
                for (unsigned dy = 0; dy < 4; ++dy) {
                    for (unsigned dx = 0; dx < 4; ++dx) {
                        const unsigned ps1 = static_cast<unsigned>(detail_color(tint, dx, dy)) | 0x8000u;
                        out[(y * 4 + dy) * (w * 4) + x * 4 + dx] = rgba15(ps1);
                    }
                }
            }
        }
        return true;
    };

    // Non-sprite polygon keys use the aligned covering upload rectangle, not the
    // full page. Preflight rejects an unsupported dimension before sampling.
    std::array<std::uint16_t, 16> palette{};
    palette.fill(0x8000);
    video->LoadImage({0, 256, 16, 1}, reinterpret_cast<const std::uint32_t*>(palette.data()));
    std::array<std::uint16_t, 16 * 26> polygon_words{};
    polygon_words.fill(0x1111);
    video->LoadImage({514, 5, 16, 26}, reinterpret_cast<const std::uint32_t*>(polygon_words.data()));
    constexpr unsigned polygon[]{
        0x25000000u,      0u, (0x4000u << 16) | (5u << 8) | 10u, 16u, (8u << 16) | (5u << 8) | 70u, 8u << 16,
        (30u << 8) | 10u,
    };
    requests.reject_poly = true;
    video->textures.bind({&requests, resolve, contains, 1});
    video->PushPrim(polygon, std::size(polygon));
    if (requests.polys != 0 || requests.contains_rejects != 1) {
        std::cerr << "Polygon preflight did not run before replacement\n";
        return false;
    }
    requests.reject_poly = false;
    video->PushPrim(polygon, std::size(polygon));
    video->PushPrim(polygon, std::size(polygon));
    if (requests.polys != 1 || pixel(2, 1) != 0xffff) {
        std::cerr << "Non-page polygon key or cache failed\n";
        return false;
    }

    // Palette upload invalidates the cached replacement, including a miss.
    constexpr unsigned rect[]{0x65000000u, 0u, 0x4000u << 16, (1u << 16) | 4u};
    video->SetTexpageMode({.tex_x = 8});
    const std::uint16_t rect_palette[]{0x8001, 0x8002, 0x8003, 0x8004};
    constexpr unsigned indices = 0x3210;
    video->LoadImage({0, 256, 4, 1}, reinterpret_cast<const std::uint32_t*>(rect_palette));
    video->LoadImage({512, 0, 1, 1}, &indices);
    video->PushPrim(rect, std::size(rect));
    video->PushPrim(rect, std::size(rect));
    if (requests.rects != 1 || pixel(1, 0) != 0xffff) {
        std::cerr << "Replacement missed palette or repeated a cached resolve\n";
        return false;
    }
    const std::uint16_t changed_palette[]{0x8001, 0x8005, 0x8003, 0x8004};
    video->LoadImage({0, 256, 4, 1}, reinterpret_cast<const std::uint32_t*>(changed_palette));
    video->PushPrim(rect, std::size(rect));
    video->PushPrim(rect, std::size(rect));
    if (requests.rects != 2 || pixel(1, 0) != 0xfc00) {
        std::cerr << "Palette upload left a stale replacement or repeated miss\n";
        return false;
    }

    // Flipped rectangles sample u+1 down. The rectangle covers 1..4 for u=3,w=4,
    // and every pixel uses the replacement instead of falling back to native.
    video->SetTexpageMode({.tex_x = 8, .tex_flip_x = 1});
    const std::uint16_t flipped_palette[]{0x8000, 0x8011, 0x8012, 0x8013, 0x8014, 0x8000, 0x8000, 0x8000};
    constexpr std::uint16_t flipped_words[]{0x3210, 0x7654};
    video->LoadImage({0, 256, 8, 1}, reinterpret_cast<const std::uint32_t*>(flipped_palette));
    video->LoadImage({512, 0, 2, 1}, reinterpret_cast<const std::uint32_t*>(flipped_words));
    constexpr unsigned flipped[]{0x65000000u, 0u, (0x4000u << 16) | 3u, (1u << 16) | 4u};
    video->PushPrim(flipped, std::size(flipped));
    if (requests.rects != 3 || pixel(0, 0) != 0xffff || pixel(1, 0) != 0x801f || pixel(2, 0) != 0x83e0 ||
        pixel(3, 0) != 0xfc00) {
        std::cerr << "Flipped rectangle partially replaced the wrong texels\n";
        return false;
    }

    // A 16x16 sprite with wrapped U 240->0 unwraps to 240..256 and requests 16x16.
    video->SetTexpageMode({});
    const std::uint16_t wrap_palette[]{0x8003, 0x8002};
    video->LoadImage({0, 256, 2, 1}, reinterpret_cast<const std::uint32_t*>(wrap_palette));
    std::array<std::uint16_t, 4 * 16> wrap_low{}, wrap_high{};
    wrap_high.fill(0x1111);
    video->LoadImage({512, 0, 4, 16}, reinterpret_cast<const std::uint32_t*>(wrap_low.data()));
    video->LoadImage({572, 0, 4, 16}, reinterpret_cast<const std::uint32_t*>(wrap_high.data()));
    constexpr unsigned sprite[]{
        0x2d000000u,       0u,       (0x4000u << 16) | 240u, 16u, 8u << 16, 16u << 16, (16u << 8) | 240u,
        (16u << 16) | 16u, 16u << 8,
    };
    video->PushPrim(sprite, std::size(sprite));
    if (requests.wrapped != 1 || pixel(0, 0) != 0xffff || pixel(15, 15) != 0xffff) {
        std::cerr << "Wrapped sprite UV did not request or render the 16x16 key\n";
        return false;
    }

    video->textures.bind({});
    video->textures.bind({&requests, resolve, contains, 1});
    video->PushPrim(sprite, std::size(sprite));
    if (requests.wrapped != 1) {
        std::cerr << "Stable pack generation missed the sprite cache\n";
        return false;
    }
    video->textures.bind({&requests, resolve, contains, 2});
    video->PushPrim(sprite, std::size(sprite));
    if (requests.wrapped != 2) {
        std::cerr << "Pack reload reused a stale sprite\n";
        return false;
    }
    video->textures.bind({});
    video->PushPrim(sprite, std::size(sprite));
    if (requests.wrapped != 2) {
        std::cerr << "Replacement survived unbinding\n";
        return false;
    }

    // High-resolution replacements keep native readbacks and expose separate
    // 4x detail blocks, including overlaps, clears and generation invalidation.
    video->textures.bind({&requests, detail_resolve, contains, 3, true});
    const auto expect_detail = [&](unsigned x, unsigned y, unsigned tint) {
        if (video->textures.detail.empty()) return false;
        const auto& block = video->textures.detail[y * 1024u + x];
        if (!block.active) return false;
        for (unsigned dy = 0; dy < 4; ++dy) {
            for (unsigned dx = 0; dx < 4; ++dx) {
                if (block.pixels[dy * 4 + dx] != static_cast<std::uint16_t>(detail_color(tint, dx, dy) | 0x8000u))
                    return false;
            }
        }
        return true;
    };
    video->PushPrim(sprite, std::size(sprite));
    if (requests.high_resolves != 1 || pixel(0, 0) != 0x8002 || !expect_detail(0, 0, 0)) {
        std::cerr << "High-resolution sprite lost native readback or detail\n";
        return false;
    }

    const std::uint16_t detail_palette[]{0x8000, 0x8003};
    std::array<std::uint16_t, 4 * 16> detail_words{};
    detail_words.fill(0x1111);
    video->LoadImage({16, 256, 2, 1}, reinterpret_cast<const std::uint32_t*>(detail_palette));
    video->LoadImage({636, 0, 4, 16}, reinterpret_cast<const std::uint32_t*>(detail_words.data()));
    constexpr unsigned overlap_sprite[]{
        0x2d000000u,      (8u << 16) | 8u,   (0x4001u << 16) | 240u, (8u << 16) | 24u, 9u << 16,
        (24u << 16) | 8u, (16u << 8) | 240u, (24u << 16) | 24u,      16u << 8,
    };
    video->PushPrim(overlap_sprite, std::size(overlap_sprite));
    if (requests.high_resolves != 2 || pixel(8, 8) != 0x8003 || !expect_detail(8, 8, 1) || !expect_detail(0, 0, 0)) {
        std::cerr << "High-resolution overlap kept the covered detail\n";
        return false;
    }

    video->textures.bind({&requests, detail_resolve, contains, 4, true});
    if (video->textures.detail.empty() || video->textures.detail[0].active) {
        std::cerr << "Generation reload kept stale detail active\n";
        return false;
    }
    video->PushPrim(sprite, std::size(sprite));
    if (requests.high_resolves != 3 || pixel(0, 0) != 0x8002 || !expect_detail(0, 0, 0)) {
        std::cerr << "Generation reload reused the cached replacement\n";
        return false;
    }

    video->ClearImage({0, 0, 16, 16}, 0, 0, 0);
    if (pixel(0, 0) != 0 || video->textures.detail[0].active) {
        std::cerr << "Clear left stale high-resolution detail\n";
        return false;
    }

    video->textures.bind({});
    if (!video->textures.detail.empty()) {
        std::cerr << "Disabled high-resolution detail was not released\n";
        return false;
    }
    return true;
}
