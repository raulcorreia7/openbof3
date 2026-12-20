// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#pragma once

#include "texture_cache.hpp"

namespace bof3::video::detail {
inline int blend_channel(int mode, int back, int front) noexcept {
    switch (mode) {
    case 0:
        return (back + front) >> 1;
    case 1:
        return std::min(kChannelMax, back + front);
    case 2:
        return std::max(0, back - front);
    default:
        return std::min(kChannelMax, back + (front >> 2));
    }
}

inline Pixel blend_rgb(int mode, Pixel dest, int r5, int g5, int b5, int mask_bits) noexcept {
    const int br = dest & kChannelMax;
    const int bg = (dest >> kChannelBits) & kChannelMax;
    const int bb = (dest >> (2 * kChannelBits)) & kChannelMax;
    const int nr = blend_channel(mode, br, r5);
    const int ng = blend_channel(mode, bg, g5);
    const int nb = blend_channel(mode, bb, b5);
    return static_cast<Pixel>(mask_bits | nr | (ng << kChannelBits) | (nb << (2 * kChannelBits)));
}

inline Pixel pack_rgb555(int r5, int g5, int b5, int mask_bits) noexcept {
    return static_cast<Pixel>(mask_bits | r5 | (g5 << kChannelBits) | (b5 << (2 * kChannelBits)));
}

inline int quantize_channel(int value) noexcept {
    return std::clamp(value, 0, kColorMax) >> kColorDropBits;
}

inline bool is_neutral_tint(const Attributes& attr) noexcept {
    return attr[0] == kNeutralTint && attr[1] == kNeutralTint && attr[2] == kNeutralTint;
}

// Display-only RGB8 view of the enhanced GPU's RGBA8 UNORM target. Native
// 15-bit VRAM remains the authority for game reads, masks and snapshots.
// A per-pixel mode tag keeps the common presentations lazy: normalized draw
// results and bit-replicated uploads are widened only when read, while an
// explicit 8-bit value is stored only for hardware blend results.
using DisplayPixel = std::uint32_t;

enum DisplayMode : std::uint8_t {
    kDisplayModeNormalized = 0,
    kDisplayModeBitReplicated = 1,
    kDisplayModeCustom = 2,
};

constexpr int kDisplayNormalized = 0;
constexpr int kDisplayAdd = 1;
constexpr int kDisplaySub = 2;
constexpr int kDisplayAddQuarter = 3;

// Normalize the five-bit channel, round once to the ten stored fraction
// bits of the GPU half-precision color and then convert to an eight-bit UNORM target.
// No floating-point mode or platform half type is needed at runtime.
constexpr auto normalized_channels() {
    std::array<unsigned, 32> channels{};
    for (unsigned i = 1; i < channels.size(); ++i) {
        const auto scale = 1u << (16 - std::bit_width(i));
        const auto half = (i * scale + 15u) / 31u;
        channels[i] = (half * 255u + scale / 2u) / scale;
    }
    return channels;
}
inline constexpr auto kExpanded = normalized_channels();
inline int expand_shaded_channel(unsigned v) {
    return static_cast<int>(kExpanded[v]);
}
inline DisplayPixel expand_shaded_rgb(Pixel word) noexcept {
    return (kExpanded[word & 31] << 16U) | (kExpanded[(word >> 5) & 31] << 8U) | kExpanded[(word >> 10) & 31];
}

// Enhanced uploads 15-bit VRAM to its GPU target with bit replication, not the
// normalized expansion used by shader writes.
inline DisplayPixel expand_uploaded_rgb(Pixel native) noexcept {
    const auto expand = [](unsigned channel) { return ((channel & 31U) << 3) | ((channel & 31U) >> 2); };
    return (static_cast<DisplayPixel>(expand(native & 31U)) << 16U) |
           (static_cast<DisplayPixel>(expand((native >> 5U) & 31U)) << 8U) |
           static_cast<DisplayPixel>(expand((native >> 10U) & 31U));
}

inline DisplayPixel read_display_pixel(const RasterState& raster, std::size_t offset, Pixel native) noexcept {
    const auto mode =
        raster.display_mode ? raster.display_mode[offset] : static_cast<std::uint8_t>(kDisplayModeNormalized);
    if (mode == kDisplayModeCustom) {
        return raster.display_custom[offset];
    }
    return mode == kDisplayModeBitReplicated ? expand_uploaded_rgb(native) : expand_shaded_rgb(native);
}

inline int display_blend_mode(const Paint& paint, const RasterState& raster) noexcept {
    if (!paint.semi || paint.software_blend || raster.check_mask != 0) {
        return kDisplayNormalized;
    }
    if (raster.blend_mode == 0) {
        return kDisplayNormalized;
    }
    if (raster.blend_mode == 2) {
        return paint.textured ? kDisplayNormalized : kDisplaySub;
    }
    if (paint.textured && raster.set_mask != 0) {
        return kDisplayNormalized;
    }
    return raster.blend_mode == 3 ? kDisplayAddQuarter : kDisplayAdd;
}

inline void prepare_blend(RasterState& raster, const Paint& paint) noexcept {
    raster.display_blend = display_blend_mode(paint, raster);
}

inline void store_shaded_pixel(Pixel& dest, const RasterState& raster) noexcept {
    if (!raster.display_mode) {
        return;
    }
    const auto offset = static_cast<std::size_t>(&dest - raster.vram);
    if (raster.display_mode[offset] != kDisplayModeNormalized) {
        raster.display_mode[offset] = kDisplayModeNormalized;
    }
}

inline void store_display_blend(Pixel& dest, Pixel old_native, const RasterState& raster, int r5, int g5,
                                int b5) noexcept {
    if (!raster.display_mode) {
        return;
    }
    const auto offset = static_cast<std::size_t>(&dest - raster.vram);
    if (raster.display_blend == kDisplayNormalized) {
        if (raster.display_mode[offset] != kDisplayModeNormalized) {
            raster.display_mode[offset] = kDisplayModeNormalized;
        }
        return;
    }
    if (raster.display_blend == kDisplayAddQuarter) {
        r5 >>= 2;
        g5 >>= 2;
        b5 >>= 2;
    }
    const int sr = expand_shaded_channel(static_cast<unsigned>(r5));
    const int sg = expand_shaded_channel(static_cast<unsigned>(g5));
    const int sb = expand_shaded_channel(static_cast<unsigned>(b5));
    const DisplayPixel old = read_display_pixel(raster, offset, old_native);
    const int dr = static_cast<int>((old >> 16U) & 0xFFU);
    const int dg = static_cast<int>((old >> 8U) & 0xFFU);
    const int db = static_cast<int>(old & 0xFFU);
    const int nr = raster.display_blend == kDisplaySub ? std::max(0, dr - sr) : std::min(255, dr + sr);
    const int ng = raster.display_blend == kDisplaySub ? std::max(0, dg - sg) : std::min(255, dg + sg);
    const int nb = raster.display_blend == kDisplaySub ? std::max(0, db - sb) : std::min(255, db + sb);
    raster.display_custom[offset] =
        (static_cast<DisplayPixel>(nr) << 16U) | (static_cast<DisplayPixel>(ng) << 8U) | static_cast<DisplayPixel>(nb);
    raster.display_mode[offset] = kDisplayModeCustom;
}

inline void write_solid_span(Pixel* row, int start, int end, Pixel solid, const RasterState& raster) noexcept {
    const int check_mask = raster.check_mask;
    if (raster.detail) {
        auto* blocks = raster.detail + (row - raster.vram);
        for (int x = start; x <= end; ++x)
            if ((row[x] & check_mask) == 0) blocks[x].active = false;
    }
    if (check_mask == 0) {
        std::fill_n(row + start, end - start + 1, solid);
        if (raster.display_mode)
            std::fill_n(raster.display_mode + (row - raster.vram) + start, end - start + 1,
                        static_cast<std::uint8_t>(kDisplayModeNormalized));
        return;
    }
    for (int x = start; x <= end; ++x) {
        if ((row[x] & check_mask) == 0) {
            row[x] = solid;
            if (raster.display_mode) raster.display_mode[(row - raster.vram) + x] = kDisplayModeNormalized;
        }
    }
}

template <bool Semi, bool Display = true>
inline void store_raw_texel(Pixel& dest, Pixel texel, const RasterState& raster, int mask_bits) noexcept {
    if constexpr (Semi) {
        if ((texel & kMask) != 0) {
            const Pixel old_native = dest;
            dest = blend_rgb(raster.blend_mode, old_native, texel & kChannelMax, (texel >> kChannelBits) & kChannelMax,
                             (texel >> (2 * kChannelBits)) & kChannelMax, mask_bits);
            if constexpr (Display)
                store_display_blend(dest, old_native, raster, texel & kChannelMax,
                                    (texel >> kChannelBits) & kChannelMax, (texel >> (2 * kChannelBits)) & kChannelMax);
            return;
        }
    }
    dest = static_cast<Pixel>(texel | raster.set_mask);
    if constexpr (Display) store_shaded_pixel(dest, raster);
}

template <bool Raw, bool Semi, bool Dither, bool Display = true>
inline void shade_and_store_texel(Pixel& dest, Pixel texel, int r, int g, int b, int dither,
                                  const RasterState& raster) noexcept {
    const int mask_bits = raster.set_mask | (texel & kMask);
    if constexpr (Raw) {
        store_raw_texel<Semi, Display>(dest, texel, raster, mask_bits);
    } else {
        const int d = Dither ? dither : 0;
        const int r5 = quantize_channel((((texel & kChannelMax) * r) >> kModulateShift) + d);
        const int g5 = quantize_channel(((((texel >> kChannelBits) & kChannelMax) * g) >> kModulateShift) + d);
        const int b5 = quantize_channel(((((texel >> (2 * kChannelBits)) & kChannelMax) * b) >> kModulateShift) + d);
        if constexpr (Semi) {
            if ((texel & kMask) != 0) {
                const Pixel old_native = dest;
                dest = blend_rgb(raster.blend_mode, old_native, r5, g5, b5, mask_bits);
                if constexpr (Display) store_display_blend(dest, old_native, raster, r5, g5, b5);
                return;
            }
        }
        dest = pack_rgb555(r5, g5, b5, mask_bits);
        if constexpr (Display) store_shaded_pixel(dest, raster);
    }
}

// Display color follows the native draw order and mask checks. Texture reads,
// framebuffer reads and snapshots continue to see the original console pixels.
inline void shade_solid_detail(Pixel& dest, bool semi, int r, int g, int b, const RasterState& raster) noexcept {
    if (!raster.detail) return;
    auto& block = raster.detail[&dest - raster.vram];
    if (!semi)
        block.active = false;
    else if (block.active)
        for (auto& sample : block.pixels) sample = blend_rgb(raster.blend_mode, sample, r, g, b, raster.set_mask);
}

inline const DetailPixels* detail_at(const RasterState& raster, int u, int v) noexcept {
    const auto& region = raster.replacement->region;
    const auto x = ((u & raster.keep_u) | raster.set_u) - region.u;
    const auto y = ((v & raster.keep_v) | raster.set_v) - region.v;
    if (x < 0 || y < 0 || x >= region.w || y >= region.h) return nullptr;
    const auto index = static_cast<std::size_t>(y * region.w + x);
    return raster.replacement->pixels[index] ? &raster.replacement->detail[index] : nullptr;
}

// Project the sixteen sample centers through the same UV planes as the parent
// pixel. Keep silhouettes and STP at native coverage, including cutout edges.
inline Pixel detail_sample(const RasterState& raster, const SpanUv& uv, const DetailPixels& center, int i) noexcept {
    const int dx = (i % 4) * 2 - 3;
    const int dy = (i / 4) * 2 - 3;
    const auto u = static_cast<int>((uv.u + (uv.u_dx * dx + uv.u_dy * dy) / 8) >> (kFracBits - 2));
    const auto v = static_cast<int>((uv.v + (uv.v_dx * dx + uv.v_dy * dy) / 8) >> (kFracBits - 2));
    const auto* block = detail_at(raster, u >> 2, v >> 2);
    return (block ? *block : center)[static_cast<unsigned>((v & 3) * 4 + (u & 3))];
}

template <bool Raw, bool Semi, bool Dither>
inline void shade_detail_texel(Pixel& dest, Pixel texel, int r, int g, int b, int dither,
                               const RasterState& raster) noexcept {
    shade_and_store_texel<Raw, Semi, Dither, false>(dest, texel, r, g, b, dither, raster);
}

template <bool Raw, bool Semi, bool Dither>
inline void shade_detail(Pixel& dest, Pixel texel, int r, int g, int b, int dither, const RasterState& raster,
                         const SpanUv& uv) noexcept {
    const auto offset = static_cast<std::size_t>(&dest - raster.vram);
    auto& block = raster.detail[offset];
    const auto* source =
        raster.replacement ? detail_at(raster, static_cast<int>(uv.u >> kFracBits), static_cast<int>(uv.v >> kFracBits))
                           : nullptr;
    const bool blend = Semi && (texel & kMask);
    if (blend && raster.backdrop) block = raster.backdrop->detail[offset - raster.backdrop->first_row];
    if (!source && !(blend && block.active)) {
        block.active = false;
        return;
    }
    if (blend && !block.active) block.pixels.fill(dest);
    block.active = true;
    const bool aligned = uv.u_dx == kOne && uv.v_dy == kOne && !uv.v_dx && !uv.u_dy;
    for (std::size_t i = 0; i < block.pixels.size(); ++i) {
        Pixel sample = texel;
        if (source) {
            const Pixel color = aligned ? (*source)[i] : detail_sample(raster, uv, *source, static_cast<int>(i));
            sample = static_cast<Pixel>((color & ~kMask) | (texel & kMask));
        }
        shade_detail_texel<Raw, Semi, Dither>(block.pixels[i], sample, r, g, b, dither, raster);
    }
}

} // namespace bof3::video::detail
