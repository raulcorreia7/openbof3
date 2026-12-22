// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#pragma once

#include <bof3/types.hpp>

#include "raster_state.hpp"

namespace bof3::video::detail {
inline Word texture_rgba(Pixel source) {
    const auto expand = [](Word x) { return ((x & 31u) << 3) | ((x & 31u) >> 2); };
    return expand(source) | (expand(source >> 5) << 8) | (expand(source >> 10) << 16) |
           (source & kMask ? 0xff000000u : 0u);
}

// The machine reads back native VRAM. Filter each 4x4 footprint before shading
// so draw masks, semi-transparency and subsequent framebuffer reads still agree.
inline Pixel filtered_texel(Word source, const Word* block, i32 stride) {
    if (!source) return 0;
    u32 r{};
    u32 g{};
    u32 b{};
    for (i32 y = 0; y < 4; ++y) {
        for (i32 x = 0; x < 4; ++x) {
            const Word p = block[y * stride + x];
            r += p & 255u;
            g += (p >> 8) & 255u;
            b += (p >> 16) & 255u;
        }
    }
    const auto channel = [](u32 sum) { return (sum * 31 + 2040) / 4080; };
    const u32 color = channel(r) | (channel(g) << 5) | (channel(b) << 10);
    // Zero is a hole. Keep unmasked black distinguishable from a discarded pixel.
    return static_cast<Pixel>((source >> 24) ? color | kMask : std::max(color, 1u));
}

// Source pixels have bit-replicated RGB channels. Dropping the low bits
// recovers the exact original word, even for masked black.
inline Pixel texture_color(Word rgba) noexcept {
    return static_cast<Pixel>(((rgba >> 3) & 31u) | ((rgba >> 6) & 0x3e0u) | ((rgba >> 9) & 0x7c00u));
}

inline void unpack_detail(DetailPixels& out, const Word* block, i32 stride, Pixel mask) noexcept {
    for (i32 v = 0; v < 4; ++v)
        for (i32 u = 0; u < 4; ++u)
            out[static_cast<usize>(v) * 4 + static_cast<usize>(u)] =
                static_cast<Pixel>(texture_color(block[v * stride + u]) | mask);
}

struct TextureRegion {
    i32 u{}, v{}, w{}, h{};
    [[nodiscard]] usize index(i32 x, i32 y) const noexcept {
        return static_cast<usize>(y) * static_cast<usize>(w) + static_cast<usize>(x);
    }
    [[nodiscard]] usize size() const noexcept { return static_cast<usize>(w) * static_cast<usize>(h); }
    bool operator==(const TextureRegion&) const = default;
};

inline bool default_window(const RasterState& raster) {
    return raster.keep_u == kColorMax && raster.keep_v == kColorMax && raster.set_u == 0 && raster.set_v == 0;
}

inline TextureRegion align_region(i32 min_u, i32 max_u, i32 min_v, i32 max_v, i32 depth) {
    const bool wrap_u = (max_u - min_u >= 255) || ((min_u & ~255) != (max_u & ~255));
    const bool wrap_v = (max_v - min_v >= 255) || ((min_v & ~255) != (max_v & ~255));
    const i32 u0 = wrap_u ? 0 : (min_u & 255);
    const i32 u1 = wrap_u ? 255 : (max_u & 255);
    const i32 v0 = wrap_v ? 0 : (min_v & 255);
    const i32 v1 = wrap_v ? 255 : (max_v & 255);
    const i32 tpw = 1 << (kDepth16 - depth);
    const i32 x0 = u0 / tpw;
    const i32 x1 = u1 / tpw + 1;
    return {x0 * tpw, v0, (x1 - x0) * tpw, v1 - v0 + 1};
}

inline TextureRegion window_region(const RasterState& raster) {
    const i32 min_u = raster.set_u;
    const i32 max_u = raster.set_u | raster.keep_u;
    const i32 min_v = raster.set_v;
    const i32 max_v = raster.set_v | raster.keep_v;
    const i32 tpw = 1 << (kDepth16 - raster.depth);
    const i32 x0 = min_u / tpw;
    const i32 x1 = max_u / tpw + 1;
    return {x0 * tpw, min_v, (x1 - x0) * tpw, max_v - min_v + 1};
}

inline void unwrap_uv_axis(std::span<Vertex> corners, usize attribute, bool horizontal, i32 mask) {
    if (mask != kColorMax) return;
    i32 raw_min = corners[0].attributes[attribute];
    i32 raw_max = raw_min;
    for (const auto& corner : corners) {
        raw_min = std::min(raw_min, corner.attributes[attribute]);
        raw_max = std::max(raw_max, corner.attributes[attribute]);
    }
    const i32 raw_span = raw_max - raw_min;
    if (raw_span <= 128) return;

    i32 pos_min = horizontal ? corners[0].x : corners[0].y;
    i32 pos_max = pos_min;
    i32 wrap_min = 512;
    i32 wrap_max = 0;
    for (const auto& corner : corners) {
        const i32 pos = horizontal ? corner.x : corner.y;
        pos_min = std::min(pos_min, pos);
        pos_max = std::max(pos_max, pos);
        const i32 raw = corner.attributes[attribute];
        const i32 unwrapped = raw < 128 ? raw + 256 : raw;
        wrap_min = std::min(wrap_min, unwrapped);
        wrap_max = std::max(wrap_max, unwrapped);
    }
    const i32 wrap_span = wrap_max - wrap_min;
    const i32 pos_span = pos_max - pos_min;
    if (wrap_span == 1 && pos_span > 2) return;
    const bool accept =
        wrap_span < raw_span && (wrap_span <= 128 || std::abs(wrap_span - pos_span) < std::abs(raw_span - pos_span));
    if (!accept) return;

    for (auto& corner : corners) {
        if (corner.attributes[attribute] < 128) corner.attributes[attribute] += 256;
    }
}

// GPU packets unwrap a UV axis that crosses the 256-texel seam before keys and
// rasterization agree. Keep the same rule when a polygon spans the seam.
inline void unwrap_polygon_uv(std::span<Vertex> corners, const RasterState& raster) {
    if (corners.empty()) return;
    unwrap_uv_axis(corners, kU, true, raster.keep_u);
    unwrap_uv_axis(corners, kV, false, raster.keep_v);
}

inline bool is_axis_aligned_uv_quad(std::span<const Vertex> corners) noexcept {
    const auto& a = corners[0];
    const auto& b = corners[1];
    const auto& c = corners[2];
    const auto& d = corners[3];
    return a.x == c.x && b.x == d.x && a.y == b.y && c.y == d.y && a.attributes[kU] == c.attributes[kU] &&
           b.attributes[kU] == d.attributes[kU] && a.attributes[kV] == b.attributes[kV] &&
           c.attributes[kV] == d.attributes[kV];
}

inline bool sprite_quad_flags(std::span<const Vertex> corners, i32 depth, bool& flipped_u) {
    if (corners.size() != kQuadVertices || !is_axis_aligned_uv_quad(corners)) return false;
    const i32 dx = corners[1].x - corners[0].x;
    const i32 dy = corners[2].y - corners[0].y;
    const i32 du = corners[1].attributes[kU] - corners[0].attributes[kU];
    const i32 dv = corners[2].attributes[kV] - corners[0].attributes[kV];
    if (dx == 0 || dy <= 0) return false;

    // Projected paletted cells retain exclusive trailing UVs up to 15/8 scale.
    const auto cell = [](i32 pixels, i32 texels) {
        return texels > 0 && texels <= 32 && texels % 8 == 0 && pixels * 8 <= texels * 15;
    };
    if ((std::abs(dx) != std::abs(du) || dy != dv) &&
        (depth == kDepth16 || !cell(std::abs(dx), std::abs(du)) || !cell(dy, dv)))
        return false;
    flipped_u = (dx > 0) != (du > 0);
    return true;
}

inline TextureRegion polygon_region(std::span<const Vertex> corners, const RasterState& raster) {
    if (!default_window(raster)) return window_region(raster);
    if (corners.empty()) return {};
    i32 min_u = corners[0].attributes[kU];
    i32 max_u = min_u;
    i32 min_v = corners[0].attributes[kV];
    i32 max_v = min_v;
    for (const auto& corner : corners) {
        min_u = std::min(min_u, corner.attributes[kU]);
        max_u = std::max(max_u, corner.attributes[kU]);
        min_v = std::min(min_v, corner.attributes[kV]);
        max_v = std::max(max_v, corner.attributes[kV]);
    }
    bool flipped_u = false;
    if (sprite_quad_flags(corners, raster.depth, flipped_u)) {
        const i32 sprite_min = min_u + (flipped_u ? 1 : 0);
        const i32 sprite_max = max_u - (flipped_u ? 0 : 1);
        const i32 sprite_max_v = max_v - 1;
        if (sprite_min >= 0 && min_v >= 0 && sprite_max <= kColorMax && sprite_max_v <= kColorMax) {
            const i32 w = sprite_max - sprite_min + 1;
            const i32 h = sprite_max_v - min_v + 1;
            if (w > 0 && h > 0) return {sprite_min, min_v, w, h};
        }
    }
    return align_region(min_u, max_u, min_v, max_v, raster.depth);
}

} // namespace bof3::video::detail
