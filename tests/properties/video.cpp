#include <bof3/video/surface.hpp>
#include <foundation/base/scalars.hpp>

#include "trial.hpp"

#include <array>
#include <bit>
#include <span>

namespace {
using foundation::scalars::i32;
using foundation::scalars::u16;
using foundation::scalars::u32;
using foundation::scalars::u8;
using foundation::scalars::usize;

using namespace bof3::video;

constexpr i32 kRefW = 32;
constexpr i32 kRefH = 24;
constexpr i32 kBaseX = -8;
constexpr i32 kBaseY = -4;
constexpr i32 kMaxW = 10;
constexpr i32 kMaxH = 6;
using Cells = std::array<u32, kRefW * kRefH>;

i32 pick(properties::Random& random, i32 lo, i32 hi) {
    return static_cast<i32>(random.range(static_cast<u32>(lo), static_cast<u32>(hi)));
}

usize ref_index(i32 x, i32 y) {
    const i32 lx = (x - kBaseX) & (width - 1);
    const i32 ly = (y - kBaseY) & (height - 1);
    properties::check(lx < kRefW && ly < kRefH, "reference window covers pixel");
    return static_cast<usize>(ly) * kRefW + static_cast<usize>(lx);
}

u32 ref_cell(const Cells& cells, i32 x, i32 y) {
    return cells[ref_index(x, y)];
}

void ref_upload(Cells& cells, const Region& r, const u8* bytes) {
    for (i32 y = 0; y < r.h; ++y)
        for (i32 x = 0; x < r.w; ++x) {
            const i32 o = (y * r.w + x) * 2;
            cells[ref_index(r.x + x, r.y + y)] = static_cast<u32>(bytes[o] | (bytes[o + 1] << 8)) | 0x10000u;
        }
}

void ref_move(Cells& cells, const Region& r, u32 x, u32 y) {
    const i32 dst_x = static_cast<i32>(x) & (width - 1);
    const i32 dst_y = static_cast<i32>(y) & (height - 1);
    u32 row[kMaxW]{};
    for (i32 j = 0; j < r.h; ++j) {
        for (i32 i = 0; i < r.w; ++i) row[i] = cells[ref_index(r.x + i, r.y + j)];
        for (i32 i = 0; i < r.w; ++i) cells[ref_index(dst_x + i, dst_y + j)] = row[i];
    }
}

u8 display_channel(u32 channel, bool replicated) {
    if (replicated) return static_cast<u8>(((channel & 31u) << 3) | ((channel & 31u) >> 2));
    const auto scale = 1u << (16u - static_cast<u32>(std::bit_width(channel)));
    return static_cast<u8>((((channel * scale + 15u) / 31u) * 255u + scale / 2u) / scale);
}

void check_read(const Surface& surface, const Cells& cells, Region r) {
    u8 actual[kRefW * kRefH * 2]{};
    const auto size = static_cast<usize>(r.w) * static_cast<usize>(r.h) * 2;
    properties::check(surface.read(r, std::span(actual, size)), "valid native read accepted");
    for (i32 y = 0; y < r.h; ++y)
        for (i32 x = 0; x < r.w; ++x) {
            const i32 o = (y * r.w + x) * 2;
            const auto expected = static_cast<u16>(ref_cell(cells, r.x + x, r.y + y));
            properties::check((actual[o] | (actual[o + 1] << 8)) == expected, "16-bit read mismatch");
        }
}

void check_render(const Surface& surface, const Cells& cells, properties::Random& random) {
    const i32 columns = pick(random, 1, kMaxW);
    const i32 rows = pick(random, 1, kMaxH);
    const i32 words = (columns * 3 + 1) / 2;
    const Region area{kBaseX + pick(random, 0, kRefW - words), kBaseY + pick(random, 0, kRefH - rows), columns, rows};
    const usize bytes = static_cast<usize>(columns * rows) * 4;
    std::array<u8, kMaxW * kMaxH * 4 + 2> native{};
    std::array<u8, kMaxW * kMaxH * 4 + 2> packed{};
    const auto output = [bytes](auto& storage) { return std::span(storage).subspan(1, bytes); };
    properties::check(surface.scale() == 1u && surface.scale(DisplayFormat::Rgb24) == 1u &&
                          surface.render({area, DisplayFormat::Rgb555, true}, output(native)) &&
                          surface.render({area, DisplayFormat::Rgb24, true}, output(packed)),
                      "valid 1x renders accepted");
    properties::check(!native.front() && !native[bytes + 1] && !packed.front() && !packed[bytes + 1],
                      "display output writes outside the supplied span");
    for (i32 y = 0; y < rows; ++y) {
        for (i32 x = 0; x < columns; ++x) {
            const auto idx = static_cast<usize>(y * columns + x) * 4 + 1;
            const auto pixel = ref_cell(cells, area.x + x, area.y + y);
            for (usize channel = 0; channel < 3; ++channel) {
                const auto color = (pixel >> (channel * 5)) & 31u;
                properties::check(native[idx + channel] == display_channel(color, (pixel >> 16) != 0),
                                  "RGB555 display mismatch");
                const auto pos = x * 3 + static_cast<i32>(channel);
                const auto word = ref_cell(cells, area.x + pos / 2, area.y + y);
                properties::check(packed[idx + channel] == static_cast<u8>(word >> ((pos & 1) * 8)),
                                  "RGB24 display mismatch");
            }
            properties::check(native[idx + 3] == 255 && packed[idx + 3] == 255, "display alpha mismatch");
        }
    }
}

} // namespace

namespace properties {

void check_video(Random& random) {
    Surface surface;
    Cells cells{};
    const Region whole{kBaseX, kBaseY, kRefW, kRefH};
    const auto color = random.next_u32();
    surface.clear(whole, static_cast<u8>(color), static_cast<u8>(color >> 8), static_cast<u8>(color >> 16));
    cells.fill(((color >> 3) & 31u) | ((color >> 6) & 0x3e0u) | ((color >> 9) & 0x7c00u));
    const auto region = [&](i32 max_w, i32 max_h) {
        const i32 w = pick(random, 1, max_w);
        const i32 h = pick(random, 1, max_h);
        return Region{kBaseX + pick(random, 0, kRefW - w), kBaseY + pick(random, 0, kRefH - h), w, h};
    };
    for (i32 step = 0; step < 6; ++step) {
        const i32 action = step == 0 ? 0 : pick(random, 0, 3);
        if (action == 0) {
            const auto r = region(kMaxW, kMaxH);
            u8 bytes[kMaxW * kMaxH * 2]{};
            const auto size = static_cast<usize>(r.w) * static_cast<usize>(r.h) * 2;
            for (usize i = 0; i < size; ++i) bytes[i] = static_cast<u8>(random.next_u32());
            properties::check(surface.upload(r, std::span(bytes, size)), "valid upload accepted");
            ref_upload(cells, r, bytes);
        } else if (action == 1) {
            const auto r = region(kMaxW, kMaxH);
            const auto dx = static_cast<u32>((kBaseX + pick(random, 0, kRefW - r.w)) & (width - 1));
            const auto dy = static_cast<u32>((kBaseY + pick(random, 0, kRefH - r.h)) & (height - 1));
            surface.move(r, dx, dy);
            ref_move(cells, r, dx, dy);
        } else if (action == 2) {
            check_read(surface, cells, region(kMaxW, kMaxH));
        } else {
            check_render(surface, cells, random);
        }
    }
    check_read(surface, cells, whole);
}

} // namespace properties
