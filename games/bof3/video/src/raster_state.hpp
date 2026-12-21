// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#pragma once

#include <bof3/types.hpp>
#include <bof3/video/surface.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace bof3::video::detail {
constexpr i32 kWidth = width;
constexpr i32 kHeight = height;
constexpr i32 kXMask = kWidth - 1;
constexpr i32 kYMask = kHeight - 1;
constexpr usize kSpanAlignment = 64;
constexpr u32 kTintShift = 7;
constexpr i32 kBlueChannelShift = 10;
constexpr u32 kCoordBits = 11U;
constexpr i32 kMask = 0x8000;
constexpr i32 kFracBits = 24;
constexpr i64 kOne = 1LL << kFracBits;

constexpr i32 kChannelBits = 5;
constexpr i32 kChannelMax = (1 << kChannelBits) - 1;
constexpr i32 kColorMax = 0xFF;
constexpr i32 kNeutralTint = 128;
constexpr i32 kColorDropBits = 3;
constexpr i32 kModulateShift = 4;
constexpr usize kColorChannels = 3;
constexpr usize kU = 3;
constexpr usize kV = 4;
constexpr usize kAttributeCount = 5;

constexpr u32 kByteBits = 8U;
constexpr u32 kHalfShift = 16U;
constexpr u32 kTopByteShift = 24U;
constexpr u32 kByteMask = 0xFFU;

constexpr i32 kDitherMask = 3;
constexpr i32 kDither[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};

constexpr i32 kPageDepthShift = 7;
constexpr i32 kPageSemiShift = 5;
constexpr i32 kTwoBitMask = 3;
constexpr i32 kPageXMask = 0xF;
constexpr i32 kPageXStep = 64;
constexpr i32 kPageYBit = 0x10;
constexpr i32 kPageYStep = 256;
constexpr i32 kDepth4 = 0;
constexpr i32 kDepth8 = 1;
constexpr i32 kDepth16 = 2;
constexpr i32 kReplacement = -1;
constexpr i32 kNibbleMask = 0xF;
[[maybe_unused]] constexpr i32 kByteShiftInt = 3;
constexpr i32 kClutXMask = 0x3F;
constexpr i32 kClutXStep = 16;
constexpr i32 kClutYShift = 6;

constexpr u32 kOpcodeShift = 24U;
constexpr u32 kShapeMask = 0x60U;
constexpr u32 kShapeLine = 0x40U;
constexpr u32 kShapeRectangle = 0x60U;
constexpr u32 kShadedBit = 0x10U;
constexpr u32 kQuadBit = 0x08U;
constexpr u32 kTexturedBit = 0x04U;
constexpr u32 kSemiBit = 0x02U;
constexpr u32 kRawBit = 0x01U;
constexpr u32 kPolylineShift = 2U;
constexpr u32 kRectSizeShift = 3U;
constexpr u32 kTwoBitField = 3U;
constexpr u32 kTriangleVertices = 3U;
constexpr u32 kQuadVertices = 4U;
constexpr std::array kRectSizes{0, 1, 8, 16};
constexpr u32 kTexpageBits = 0x1FFU;
constexpr u32 kRectWidthMask = 0x3FFU;
constexpr u32 kRectHeightMask = 0x1FFU;

constexpr i32 kLineFracBits = 32;
constexpr i64 kLineOne = i64{1} << kLineFracBits;
constexpr i64 kLineHalf = kLineOne / 2;
constexpr i64 kLineBias = 1024;

constexpr i32 kRgb24Bytes = 3;
constexpr u32 kRedShift = 16U;

using Word = u32;
using Pixel = u16;
using Attributes = std::array<i32, kAttributeCount>;

struct Vertex {
    i32 x;
    i32 y;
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
    i32 clut{};
    bool software_blend{};
};

struct Plane {
    i64 base;
    i64 dx;
    i64 dy;
};

struct SpanBounds {
    i32 y0;
    i32 y1;
    i32 left;
    i32 right;
};

struct SpanColor {
    i64 r;
    i64 r_dx;
    i64 g;
    i64 g_dx;
    i64 b;
    i64 b_dx;
};

struct SpanUv {
    i64 u;
    i64 u_dx;
    i64 v;
    i64 v_dx;
    i64 u_dy, v_dy;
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
    usize first_row{};

    bool capture(std::span<const Vertex> corners, const Paint& paint, const Pixel* vram, SpanBounds clip,
                 const DetailBlock* blocks) {
        if (!paint.textured || !paint.semi || corners.size() != kQuadVertices) return false;
        const auto& b = corners[1];
        const auto& c = corners[2];
        const auto& d = corners[3];
        const auto side = [&](const Vertex& p) { return (c.x - b.x) * (p.y - b.y) - (c.y - b.y) * (p.x - b.x); };
        const i32 first = side(corners.front());
        const i32 last = side(d);
        if (!first || !last || (first < 0) != (last < 0)) return false;

        // Only the second triangle needs the original mask and background.
        const i32 top = std::max(clip.y0, std::min({b.y, c.y, d.y}));
        const i32 bottom = std::min(clip.y1, std::max({b.y, c.y, d.y}));
        const i32 left = std::max(clip.left, std::min({b.x, c.x, d.x}));
        const i32 right = std::min(clip.right, std::max({b.x, c.x, d.x}));
        if (top > bottom || left > right) return false;
        first_row = static_cast<usize>(top) * kWidth;
        const auto required = static_cast<usize>(bottom - top + 1) * kWidth;
        if (pixels.size() < required) pixels.resize(required);
        if (blocks && detail.size() < required) detail.resize(required);
        for (usize row = 0; row < required; row += kWidth) {
            std::copy_n(vram + first_row + row + left, right - left + 1, pixels.data() + row + left);
            if (blocks) std::copy_n(blocks + first_row + row + left, right - left + 1, detail.data() + row + left);
        }
        return true;
    }

    const Pixel* row(usize offset) const noexcept { return pixels.data() + (offset - first_row); }
};

struct RasterState {
    const TextureEntry* replacement{};
    DetailBlock* detail{};
    const QuadBackdrop* backdrop = nullptr;
    const Pixel* vram = nullptr;
    u8* display_mode = nullptr;
    u32* display_custom = nullptr;
    i32 display_blend = 0;
    const Pixel* clut_row = nullptr;
    const Pixel* clut_base = nullptr;
    i32 clut_x = 0;
    i32 page_x = 0;
    i32 page_y = 0;
    i32 keep_u = kColorMax;
    i32 keep_v = kColorMax;
    i32 set_u = 0;
    i32 set_v = 0;
    i32 set_mask = 0;
    i32 check_mask = 0;
    i32 blend_mode = 0;
    i32 depth = 0;
};

constexpr Word expand_channel(Word channel) noexcept {
    return (channel * 255U + 15U) / 31U;
}

constexpr Word expand_rgb555(Pixel p) noexcept {
    const Word w = p;
    const Word r = w & static_cast<Word>(kChannelMax);
    const Word g = (w >> kChannelBits) & static_cast<Word>(kChannelMax);
    const Word b = (w >> (2 * kChannelBits)) & static_cast<Word>(kChannelMax);
    return (expand_channel(r) << kRedShift) | (expand_channel(g) << kByteBits) | expand_channel(b);
}

inline Pixel pack_rgb8(u8 r, u8 g, u8 b) noexcept {
    return static_cast<Pixel>((r >> kColorDropBits) | ((g >> kColorDropBits) << kChannelBits) |
                              ((b >> kColorDropBits) << (2 * kChannelBits)));
}

inline usize word_offset(i32 x, i32 y) noexcept {
    return (static_cast<usize>(y & kYMask) * kWidth) + static_cast<usize>(x & kXMask);
}

// Packet vertices encode coordinates in signed eleven-bit fields.
constexpr i32 coordinate(Word value) noexcept {
    constexpr Word sign_bit = 1u << (kCoordBits - 1);
    return static_cast<i32>((value & (sign_bit - 1))) - static_cast<i32>(value & sign_bit);
}

} // namespace bof3::video::detail
