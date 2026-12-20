// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#pragma once

#include <bof3/video/surface.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace bof3::video::detail {
constexpr int kWidth = width;
constexpr int kHeight = height;
constexpr int kXMask = kWidth - 1;
constexpr int kYMask = kHeight - 1;
constexpr std::size_t kSpanAlignment = 64;
constexpr unsigned kTintShift = 7;
constexpr int kBlueChannelShift = 10;
constexpr unsigned kCoordBits = 11U;
constexpr int kMask = 0x8000;
constexpr int kFracBits = 24;
constexpr std::int64_t kOne = 1LL << kFracBits;

constexpr int kChannelBits = 5;
constexpr int kChannelMax = (1 << kChannelBits) - 1;
constexpr int kColorMax = 0xFF;
constexpr int kNeutralTint = 128;
constexpr int kColorDropBits = 3;
constexpr int kModulateShift = 4;
constexpr std::size_t kColorChannels = 3;
constexpr std::size_t kU = 3;
constexpr std::size_t kV = 4;
constexpr std::size_t kAttributeCount = 5;

constexpr unsigned kByteBits = 8U;
constexpr unsigned kHalfShift = 16U;
constexpr unsigned kTopByteShift = 24U;
constexpr std::uint32_t kByteMask = 0xFFU;

constexpr int kDitherMask = 3;
constexpr int kDither[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};

constexpr int kPageDepthShift = 7;
constexpr int kPageSemiShift = 5;
constexpr int kTwoBitMask = 3;
constexpr int kPageXMask = 0xF;
constexpr int kPageXStep = 64;
constexpr int kPageYBit = 0x10;
constexpr int kPageYStep = 256;
constexpr int kDepth4 = 0;
constexpr int kDepth8 = 1;
constexpr int kDepth16 = 2;
constexpr int kReplacement = -1;
constexpr int kNibbleMask = 0xF;
[[maybe_unused]] constexpr int kByteShiftInt = 3;
constexpr int kClutXMask = 0x3F;
constexpr int kClutXStep = 16;
constexpr int kClutYShift = 6;

constexpr unsigned kOpcodeShift = 24U;
constexpr std::uint32_t kShapeMask = 0x60U;
constexpr std::uint32_t kShapeLine = 0x40U;
constexpr std::uint32_t kShapeRectangle = 0x60U;
constexpr std::uint32_t kShadedBit = 0x10U;
constexpr std::uint32_t kQuadBit = 0x08U;
constexpr std::uint32_t kTexturedBit = 0x04U;
constexpr std::uint32_t kSemiBit = 0x02U;
constexpr std::uint32_t kRawBit = 0x01U;
constexpr unsigned kPolylineShift = 2U;
constexpr unsigned kRectSizeShift = 3U;
constexpr std::uint32_t kTwoBitField = 3U;
constexpr unsigned kTriangleVertices = 3U;
constexpr unsigned kQuadVertices = 4U;
constexpr std::array kRectSizes{0, 1, 8, 16};
constexpr std::uint32_t kTexpageBits = 0x1FFU;
constexpr std::uint32_t kRectWidthMask = 0x3FFU;
constexpr std::uint32_t kRectHeightMask = 0x1FFU;

constexpr int kLineFracBits = 32;
constexpr std::int64_t kLineOne = std::int64_t{1} << kLineFracBits;
constexpr std::int64_t kLineHalf = kLineOne / 2;
constexpr std::int64_t kLineBias = 1024;

constexpr int kRgb24Bytes = 3;
constexpr unsigned kRedShift = 16U;

using Word = std::uint32_t;
using Pixel = std::uint16_t;
using Attributes = std::array<int, kAttributeCount>;

struct Vertex {
    int x;
    int y;
    Attributes attributes;
};

struct TextureEntry;
struct Paint {
    bool textured{};
    bool raw{};
    bool semi{};
    bool dither{};
    bool shaded{};
    const TextureEntry* replacement{};
    bool vertical_gradient{};
    int clut{};
    bool software_blend{};
};

struct Plane {
    std::int64_t base;
    std::int64_t dx;
    std::int64_t dy;
};

struct SpanBounds {
    int y0;
    int y1;
    int left;
    int right;
};

struct SpanColor {
    std::int64_t r;
    std::int64_t r_dx;
    std::int64_t g;
    std::int64_t g_dx;
    std::int64_t b;
    std::int64_t b_dx;
};

struct SpanUv {
    std::int64_t u;
    std::int64_t u_dx;
    std::int64_t v;
    std::int64_t v_dx;
    std::int64_t u_dy, v_dy;
};

using DetailPixels = std::array<Pixel, 16>;

// Only pixels touched by a replacement need a separate display footprint.
struct DetailBlock {
    DetailPixels pixels{};
    bool active{};
};

// Enhanced's software blend pass samples one destination for both triangles.
// Only a folded textured translucent quad can cover the same pixel twice.
struct QuadBackdrop {
    std::vector<Pixel> pixels;
    std::vector<DetailBlock> detail;
    std::size_t first_row{};

    bool capture(std::span<const Vertex> corners, const Paint& paint, const Pixel* vram, SpanBounds clip,
                 const DetailBlock* blocks) {
        if (!paint.textured || !paint.semi || corners.size() != kQuadVertices) return false;
        const auto& b = corners[1];
        const auto& c = corners[2];
        const auto& d = corners[3];
        const auto side = [&](const Vertex& p) { return (c.x - b.x) * (p.y - b.y) - (c.y - b.y) * (p.x - b.x); };
        const int first = side(corners.front());
        const int last = side(d);
        if (!first || !last || (first < 0) != (last < 0)) return false;

        // Only the second triangle needs the original mask and background.
        const int top = std::max(clip.y0, std::min({b.y, c.y, d.y}));
        const int bottom = std::min(clip.y1, std::max({b.y, c.y, d.y}));
        const int left = std::max(clip.left, std::min({b.x, c.x, d.x}));
        const int right = std::min(clip.right, std::max({b.x, c.x, d.x}));
        if (top > bottom || left > right) return false;
        first_row = static_cast<std::size_t>(top) * kWidth;
        const auto required = static_cast<std::size_t>(bottom - top + 1) * kWidth;
        if (pixels.size() < required) pixels.resize(required);
        if (blocks && detail.size() < required) detail.resize(required);
        for (std::size_t row = 0; row < required; row += kWidth) {
            std::copy_n(vram + first_row + row + left, right - left + 1, pixels.data() + row + left);
            if (blocks) std::copy_n(blocks + first_row + row + left, right - left + 1, detail.data() + row + left);
        }
        return true;
    }

    const Pixel* row(std::size_t offset) const noexcept { return pixels.data() + (offset - first_row); }
};

struct RasterState {
    const TextureEntry* replacement{};
    DetailBlock* detail{};
    const QuadBackdrop* backdrop = nullptr;
    const Pixel* vram = nullptr;
    std::uint8_t* display_mode = nullptr;
    std::uint32_t* display_custom = nullptr;
    int display_blend = 0;
    const Pixel* clut_row = nullptr;
    const Pixel* clut_base = nullptr;
    int clut_x = 0;
    int page_x = 0;
    int page_y = 0;
    int keep_u = kColorMax;
    int keep_v = kColorMax;
    int set_u = 0;
    int set_v = 0;
    int set_mask = 0;
    int check_mask = 0;
    int blend_mode = 0;
    int depth = 0;
};

inline Word expand_channel(Word channel) noexcept {
    return (channel * 255U + 15U) / 31U;
}

inline Word expand_rgb555(Pixel p) noexcept {
    const Word w = p;
    const Word r = w & static_cast<Word>(kChannelMax);
    const Word g = (w >> kChannelBits) & static_cast<Word>(kChannelMax);
    const Word b = (w >> (2 * kChannelBits)) & static_cast<Word>(kChannelMax);
    return (expand_channel(r) << kRedShift) | (expand_channel(g) << kByteBits) | expand_channel(b);
}

inline Pixel pack_rgb8(std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept {
    return static_cast<Pixel>((r >> kColorDropBits) | ((g >> kColorDropBits) << kChannelBits) |
                              ((b >> kColorDropBits) << (2 * kChannelBits)));
}

inline std::size_t word_offset(int x, int y) noexcept {
    return (static_cast<std::size_t>(y & kYMask) * kWidth) + static_cast<std::size_t>(x & kXMask);
}

// Packet vertices encode coordinates in signed eleven-bit fields.
constexpr int coordinate(Word value) noexcept {
    constexpr Word sign_bit = 1u << (kCoordBits - 1);
    return static_cast<int>((value & (sign_bit - 1))) - static_cast<int>(value & sign_bit);
}

} // namespace bof3::video::detail
