// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#pragma once

#include <bof3/types.hpp>

#include "texture_region.hpp"

namespace bof3::video::detail {
struct TextureEntry {
    TextureRegion region;
    i32 depth{};
    std::vector<Pixel> source;
    std::vector<Pixel> pixels;
    std::vector<DetailPixels> detail;

    // Compare the packed words and palette, including after a draw or upload
    // inside the same tick. Cache misses as well as successful replacements.
    bool unchanged(const RasterState& raster, TextureRegion area) {
        const i32 shift = kDepth16 - raster.depth;
        const i32 left = area.u >> shift;
        const i32 width = ((area.u + area.w - 1) >> shift) + 1 - left;
        i32 palette = 0;
        if (raster.depth == kDepth4) palette = 16;
        if (raster.depth == kDepth8) palette = 256;
        bool same = region == area && depth == raster.depth;
        region = area;
        depth = raster.depth;
        source.resize(static_cast<usize>(width) * static_cast<usize>(area.h) + static_cast<usize>(palette));
        Pixel* out = source.data();
        const auto append = [&](const Pixel* row, i32 size) {
            if (same && !std::equal(row, row + size, out)) same = false;
            if (!same) std::copy_n(row, size, out);
            out += size;
        };
        const i32 start = (raster.page_x + left) & kXMask;
        const i32 contiguous = std::min(width, kWidth - start);
        for (i32 y = 0; y < area.h; ++y) {
            const auto* row = raster.vram + (raster.page_y + area.v + y) * kWidth;
            append(row + start, contiguous);
            if (contiguous < width) append(row, width - contiguous);
        }
        const i32 first = std::min(palette, kWidth - raster.clut_x);
        append(raster.clut_base, first);
        append(raster.clut_row, palette - first);
        return same;
    }
};

template <typename Fn> void dispatch_depth(const RasterState& raster, Fn&& fn) {
    if (raster.replacement) {
        fn.template operator()<kReplacement>();
        return;
    }
    const i32 depth = raster.depth;
    if (depth == kDepth4) {
        fn.template operator()<kDepth4>();
    } else if (depth == kDepth8) {
        fn.template operator()<kDepth8>();
    } else {
        fn.template operator()<kDepth16>();
    }
}

template <i32 Depth>
inline Pixel sample_texel_row(const RasterState& raster, const Pixel* tex_row, i32 u_raw) noexcept {
    const i32 u = (u_raw & raster.keep_u) | raster.set_u;
    if constexpr (Depth == kReplacement) {
        const auto& area = raster.replacement->region;
        const i32 x = u - area.u;
        const i32 y = static_cast<i32>((tex_row - raster.vram) / kWidth) - raster.page_y - area.v;
        if (x >= 0 && x < area.w && y >= 0 && y < area.h) return raster.replacement->pixels[area.index(x, y)];
        if (raster.depth == kDepth4) return sample_texel_row<kDepth4>(raster, tex_row, u_raw);
        if (raster.depth == kDepth8) return sample_texel_row<kDepth8>(raster, tex_row, u_raw);
    }
    if constexpr (Depth == kDepth4) {
        const i32 packed = tex_row[(raster.page_x + (u >> 2)) & kXMask];
        const i32 index = (packed >> ((u & kTwoBitMask) << 2)) & kNibbleMask;
        return raster.clut_base[index];
    } else if constexpr (Depth == kDepth8) {
        const i32 packed = tex_row[(raster.page_x + (u >> 1)) & kXMask];
        const i32 index = (packed >> ((u & 1) * 8)) & 255;
        return raster.clut_row[(raster.clut_x + index) & kXMask];
    } else {
        return tex_row[(raster.page_x + u) & kXMask];
    }
}

template <i32 Depth> inline Pixel sample_texel(const RasterState& raster, i32 u_raw, i32 v_raw) noexcept {
    const i32 v = (v_raw & raster.keep_v) | raster.set_v;
    const Pixel* tex_row = raster.vram + (static_cast<usize>((raster.page_y + v) & kYMask) * kWidth);
    return sample_texel_row<Depth>(raster, tex_row, u_raw);
}

struct TextureCache {
    TextureSource bindings{};
    u64 generation{};
    uptr source_identity{};
    // Polygons and sprites alternate on the same page, origin and CLUT; keep
    // their covering rectangles in separate slots so neither invalidates the other.
    std::array<TextureEntry, 64> polygons;
    std::array<TextureEntry, 64> sprites;
    std::vector<Word> native;
    std::vector<Word> scaled;
    std::vector<DetailBlock> detail;
    std::vector<DetailBlock> transfer_row;

    DetailBlock* surface() noexcept { return detail.empty() ? nullptr : detail.data(); }

    void reset_detail() noexcept {
        for (auto& block : detail) block.active = false;
    }

    void bind(const TextureSource& next) {
        bindings = next;
        const bool changed = next.high_resolution != (surface() != nullptr);
        const auto identity = reinterpret_cast<uptr>(next.context);
        if (!changed && next.generation && next.generation == generation && identity == source_identity) return;
        if (next.high_resolution) {
            if (changed) {
                transfer_row.resize(kWidth);
                detail.resize(kWidth * kHeight);
            } else {
                reset_detail();
            }
        } else if (changed) {
            std::vector<DetailBlock>().swap(detail);
            std::vector<DetailBlock>().swap(transfer_row);
            for (auto& entry : polygons) entry.detail = std::vector<DetailPixels>{};
            for (auto& entry : sprites) entry.detail = std::vector<DetailPixels>{};
        }
        generation = next.generation;
        source_identity = identity;
        for (auto& entry : polygons) entry.region = {};
        for (auto& entry : sprites) entry.region = {};
    }

    static bool in_page_bounds(TextureRegion area) noexcept {
        return area.w > 0 && area.h > 0 && area.u >= 0 && area.v >= 0 && area.u + area.w <= 256 &&
               area.v + area.h <= 256;
    }

    [[nodiscard]] TextureRegion normalize_lookup_region(const RasterState& raster, TextureRegion area) const noexcept {
        if (!default_window(raster)) {
            area = window_region(raster);
        } else if (!in_page_bounds(area)) {
            if (area.w <= 0 || area.h <= 0) return {};
            area = align_region(area.u, area.u + area.w - 1, area.v, area.v + area.h - 1, raster.depth);
        }
        if (!in_page_bounds(area)) return {};
        if (bindings.contains &&
            !bindings.contains(bindings.context, static_cast<u32>(area.w), static_cast<u32>(area.h)))
            return {};
        return area;
    }

    const TextureEntry* resolve_entry(RasterState raster, TextureRegion area, TextureEntry& entry) {
        raster.keep_u = raster.keep_v = kColorMax;
        raster.set_u = raster.set_v = 0;
        native.resize(area.size());
        dispatch_depth(raster, [&]<i32 Depth>() {
            auto out = native.begin();
            for (i32 y = 0; y < area.h; ++y)
                for (i32 x = 0; x < area.w; ++x)
                    *out++ = texture_rgba(sample_texel<Depth>(raster, area.u + x, area.v + y));
        });
        if (scaled.size() < native.size() * 16) scaled.resize(native.size() * 16);
        if (!bindings.resolve(bindings.context, static_cast<u32>(area.w), static_cast<u32>(area.h), native.data(),
                              scaled.data())) {
            entry.pixels.clear();
            return nullptr;
        }
        entry.pixels.resize(native.size());
        if (bindings.high_resolution) entry.detail.resize(native.size());
        for (i32 y = 0; y < area.h; ++y) {
            for (i32 x = 0; x < area.w; ++x) {
                const auto i = area.index(x, y);
                const auto* block = scaled.data() + y * area.w * 16 + x * 4;
                if (!bindings.high_resolution) {
                    entry.pixels[i] = filtered_texel(native[i], block, area.w * 4);
                    continue;
                }
                // Native coverage and blend mode belong to the unmodified texture.
                const Pixel mask = (native[i] >> 24) ? kMask : 0;
                entry.pixels[i] = static_cast<Pixel>(texture_color(native[i]) | mask);
                unpack_detail(entry.detail[i], block, area.w * 4, mask);
            }
        }
        return &entry;
    }

    const TextureEntry* lookup(RasterState raster, TextureRegion area, bool polygon = false) {
        area = normalize_lookup_region(raster, area);
        if (area.w <= 0) return nullptr;

        const auto page = static_cast<u32>((raster.page_x >> 6) + (raster.page_y >> 4));
        const auto palette = static_cast<u32>((raster.clut_row - raster.vram) / kWidth + (raster.clut_x >> 4));
        const auto origin = static_cast<u32>((area.u >> 2) * 7 + (area.v >> 2) * 13);
        const auto key = page + (raster.depth == kDepth16 ? 0u : palette);
        auto& entry = polygon ? polygons[(key + origin) % polygons.size()] : sprites[(key + origin) % sprites.size()];
        if (entry.unchanged(raster, area)) return entry.pixels.empty() ? nullptr : &entry;
        return resolve_entry(raster, area, entry);
    }
};

} // namespace bof3::video::detail
