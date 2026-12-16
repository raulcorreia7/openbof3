#include "software.inc"

#include <iostream>
#include <memory>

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
    return true;
}
