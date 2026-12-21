#include <bof3/video/surface.hpp>

#include "trial.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace {

using namespace bof3::video;

constexpr int kRefW = 32, kRefH = 24, kBaseX = -8, kBaseY = -4, kMaxW = 10, kMaxH = 6;
using Cells = std::array<std::uint32_t, kRefW * kRefH>;

int pick(properties::Random& random, int lo, int hi) {
    return static_cast<int>(random.range(static_cast<unsigned>(lo), static_cast<unsigned>(hi)));
}

std::size_t ref_index(int x, int y) {
    const int lx = (x - kBaseX) & (width - 1);
    const int ly = (y - kBaseY) & (height - 1);
    properties::check(lx < kRefW && ly < kRefH, "reference window covers pixel");
    return static_cast<std::size_t>(ly) * kRefW + static_cast<std::size_t>(lx);
}

std::uint32_t ref_cell(const Cells& cells, int x, int y) {
    return cells[ref_index(x, y)];
}

void ref_upload(Cells& cells, const Region& r, const std::uint8_t* bytes) {
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            const int o = (y * r.w + x) * 2;
            cells[ref_index(r.x + x, r.y + y)] = static_cast<std::uint32_t>(bytes[o] | (bytes[o + 1] << 8)) | 0x10000u;
        }
}

void ref_move(Cells& cells, const Region& r, unsigned x, unsigned y) {
    const int dst_x = static_cast<int>(x) & (width - 1);
    const int dst_y = static_cast<int>(y) & (height - 1);
    std::uint32_t row[kMaxW]{};
    for (int j = 0; j < r.h; ++j) {
        for (int i = 0; i < r.w; ++i) row[i] = cells[ref_index(r.x + i, r.y + j)];
        for (int i = 0; i < r.w; ++i) cells[ref_index(dst_x + i, dst_y + j)] = row[i];
    }
}

std::uint8_t display_channel(unsigned channel, bool replicated) {
    if (replicated) return static_cast<std::uint8_t>(((channel & 31u) << 3) | ((channel & 31u) >> 2));
    const auto scale = 1u << (16u - static_cast<unsigned>(std::bit_width(channel)));
    return static_cast<std::uint8_t>((((channel * scale + 15u) / 31u) * 255u + scale / 2u) / scale);
}

void check_read(const Surface& surface, const Cells& cells, Region r) {
    std::uint8_t actual[kRefW * kRefH * 2]{};
    const auto size = static_cast<std::size_t>(r.w) * static_cast<std::size_t>(r.h) * 2;
    properties::check(surface.read(r, std::span(actual, size)), "valid native read accepted");
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            const int o = (y * r.w + x) * 2;
            const auto expected = static_cast<std::uint16_t>(ref_cell(cells, r.x + x, r.y + y));
            properties::check((actual[o] | (actual[o + 1] << 8)) == expected, "16-bit read mismatch");
        }
}

void check_render(const Surface& surface, const Cells& cells, properties::Random& random) {
    const Region area{kBaseX + pick(random, 0, kRefW - 2), kBaseY + pick(random, 0, kRefH - 1), 1, 1};
    std::uint8_t rgba[2][4]{};
    properties::check(surface.scale() == 1u && surface.scale(DisplayFormat::Rgb24) == 1u &&
                          surface.render({area, DisplayFormat::Rgb555, true}, std::span(rgba[0], 4)) &&
                          surface.render({area, DisplayFormat::Rgb24, true}, std::span(rgba[1], 4)),
                      "valid 1x renders accepted");
    const auto value = ref_cell(cells, area.x, area.y);
    const unsigned native = value & 0xffffu;
    const bool rep = (value >> 16) != 0;
    properties::check(rgba[0][0] == display_channel(native & 31u, rep) &&
                          rgba[0][1] == display_channel((native >> 5) & 31u, rep) &&
                          rgba[0][2] == display_channel((native >> 10) & 31u, rep) && rgba[0][3] == 255,
                      "RGB555 display mismatch");
    const auto next = ref_cell(cells, area.x + 1, area.y);
    properties::check(rgba[1][0] == static_cast<std::uint8_t>(value) &&
                          rgba[1][1] == static_cast<std::uint8_t>(value >> 8) &&
                          rgba[1][2] == static_cast<std::uint8_t>(next) && rgba[1][3] == 255,
                      "RGB24 display mismatch");
}

} // namespace

namespace properties {

void check_video(Random& random) {
    Surface surface;
    Cells cells{};
    const Region whole{kBaseX, kBaseY, kRefW, kRefH};
    const auto color = random.next_u32();
    surface.clear(whole, static_cast<std::uint8_t>(color), static_cast<std::uint8_t>(color >> 8),
                  static_cast<std::uint8_t>(color >> 16));
    cells.fill(((color >> 3) & 31u) | ((color >> 6) & 0x3e0u) | ((color >> 9) & 0x7c00u));
    const auto region = [&](int max_w, int max_h) {
        const int w = pick(random, 1, max_w);
        const int h = pick(random, 1, max_h);
        return Region{kBaseX + pick(random, 0, kRefW - w), kBaseY + pick(random, 0, kRefH - h), w, h};
    };
    for (int step = 0; step < 6; ++step) {
        const int action = step == 0 ? 0 : pick(random, 0, 3);
        if (action == 0) {
            const auto r = region(kMaxW, kMaxH);
            std::uint8_t bytes[kMaxW * kMaxH * 2]{};
            const auto size = static_cast<std::size_t>(r.w) * static_cast<std::size_t>(r.h) * 2;
            for (std::size_t i = 0; i < size; ++i) bytes[i] = static_cast<std::uint8_t>(random.next_u32());
            properties::check(surface.upload(r, std::span(bytes, size)), "valid upload accepted");
            ref_upload(cells, r, bytes);
        } else if (action == 1) {
            const auto r = region(kMaxW, kMaxH);
            const auto dx = static_cast<unsigned>((kBaseX + pick(random, 0, kRefW - r.w)) & (width - 1));
            const auto dy = static_cast<unsigned>((kBaseY + pick(random, 0, kRefH - r.h)) & (height - 1));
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
