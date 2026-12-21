// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#pragma once

#include <bof3/types.hpp>

#include "shading.hpp"

namespace bof3::video::detail {
inline i32 floor_div(i32 numerator, i32 denominator) noexcept {
    return (numerator / denominator) - (numerator % denominator < 0 ? 1 : 0);
}

struct EdgeStepper {
    i32 dx = 0;
    i32 dy = 0;
    i32 abs_dy = 0;
    i32 q = 0;
    i32 r = 0;
    i32 step_q = 0;
    i32 step_r = 0;
    i32 rest = 0;

    void clip(i32& left, i32& right) const noexcept {
        if (dy < 0) {
            left = std::max(left, -q);
        } else if (dy > 0) {
            right = std::min(right, q);
        } else if (rest < 0) {
            right = left - 1;
        }
    }

    void advance() noexcept {
        if (dy != 0) {
            q += step_q;
            r += step_r;
            if (r >= abs_dy) {
                r -= abs_dy;
                ++q;
            }
        } else {
            rest += dx;
        }
    }
};

inline EdgeStepper make_edge_stepper(const Vertex& a, const Vertex& b, i32 y0) noexcept {
    EdgeStepper e{};
    e.dx = b.x - a.x;
    e.dy = b.y - a.y;
    const i32 threshold = (e.dy < 0 || (e.dy == 0 && e.dx > 0)) ? 0 : 1;
    e.rest = (e.dx * (y0 - a.y)) + (e.dy * a.x) - threshold;
    if (e.dy != 0) {
        e.abs_dy = std::abs(e.dy);
        e.q = floor_div(e.rest, e.abs_dy);
        e.r = e.rest - (e.q * e.abs_dy);
        e.step_q = floor_div(e.dx, e.abs_dy);
        e.step_r = e.dx - (e.step_q * e.abs_dy);
    }
    return e;
}

inline Plane attribute_plane(const Vertex& a, const Vertex& b, const Vertex& c, i32 area, usize index) noexcept {
    const auto u = static_cast<i64>(b.attributes[index] - a.attributes[index]) * kOne;
    const auto v = static_cast<i64>(c.attributes[index] - a.attributes[index]) * kOne;
    const auto dx = ((u * (c.y - a.y)) - (v * (b.y - a.y))) / area;
    const auto dy = ((v * (b.x - a.x)) - (u * (c.x - a.x))) / area;
    const auto base = (static_cast<i64>(a.attributes[index]) * kOne) + (kOne / 2) + (index >= kU ? kOne / 4096 : 0) -
                      (a.x * dx) - (a.y * dy);
    return {base, dx, dy};
}

inline i32 orient_triangle(Vertex& a, Vertex& b, Vertex& c) noexcept {
    if (std::pair{b.x, b.y} < std::pair{a.x, a.y}) {
        std::swap(a, b);
    }
    if (std::pair{c.x, c.y} < std::pair{a.x, a.y}) {
        std::swap(a, c);
    }
    const i32 area = ((b.x - a.x) * (c.y - a.y)) - ((b.y - a.y) * (c.x - a.x));
    if (area < 0) {
        std::swap(b, c);
    }
    return std::abs(area);
}

inline i64 line_step(i64 delta, i32 steps) noexcept {
    if (steps == 0) {
        return 0;
    }
    return ((delta * kLineOne) + (delta < 0 ? 1 - steps : steps - 1)) / steps;
}

template <typename Fn> void dispatch_bool(bool flag, Fn&& fn) {
    if (flag) {
        fn.template operator()<true>();
    } else {
        fn.template operator()<false>();
    }
}

struct ColorPlanes {
    Plane r{};
    Plane g{};
    Plane b{};
};

template <bool Shaded>
inline ColorPlanes make_color_planes(const Vertex& a, const Vertex& b, const Vertex& c, i32 area) noexcept {
    if constexpr (!Shaded) {
        return {};
    } else {
        return {
            .r = attribute_plane(a, b, c, area, 0),
            .g = attribute_plane(a, b, c, area, 1),
            .b = attribute_plane(a, b, c, area, 2),
        };
    }
}

template <bool Shaded>
inline SpanColor span_color_at(const ColorPlanes& planes, const Vertex& a, i32 start, i32 y) noexcept {
    if constexpr (!Shaded) {
        return {
            .r = a.attributes[0],
            .r_dx = 0,
            .g = a.attributes[1],
            .g_dx = 0,
            .b = a.attributes[2],
            .b_dx = 0,
        };
    } else {
        return {
            .r = planes.r.base + (planes.r.dx * start) + (planes.r.dy * y),
            .r_dx = planes.r.dx,
            .g = planes.g.base + (planes.g.dx * start) + (planes.g.dy * y),
            .g_dx = planes.g.dx,
            .b = planes.b.base + (planes.b.dx * start) + (planes.b.dy * y),
            .b_dx = planes.b.dx,
        };
    }
}

template <bool Shaded> i32 channel_at(i64 value) noexcept {
    if constexpr (Shaded) {
        return static_cast<i32>(value >> kFracBits);
    } else {
        return static_cast<i32>(value);
    }
}

template <bool Shaded> void advance_color(SpanColor& color) noexcept {
    if constexpr (Shaded) {
        color.r += color.r_dx;
        color.g += color.g_dx;
        color.b += color.b_dx;
    }
}

template <bool Dither> i32 dither_at(const i32* dither_row, i32 x) noexcept {
    if constexpr (Dither) {
        return dither_row[x & kDitherMask];
    } else {
        return 0;
    }
}

inline void shade_flat_span(Pixel* dst, const Pixel* texels, i32 count, i32 r, i32 g, i32 b, i32 set_mask) noexcept {
    for (i32 i = 0; i < count; ++i) {
        const Pixel texel = texels[i];
        if (texel != 0) {
            const i32 mask_bits = set_mask | (texel & kMask);
            const i32 r5 = std::min(((texel & kChannelMax) * r) >> kTintShift, kChannelMax);
            const i32 g5 = std::min((((texel >> kChannelBits) & kChannelMax) * g) >> kTintShift, kChannelMax);
            const i32 b5 = std::min((((texel >> kBlueChannelShift) & kChannelMax) * b) >> kTintShift, kChannelMax);
            dst[i] = pack_rgb555(r5, g5, b5, mask_bits);
        }
    }
}

template <i32 Depth>
inline void draw_opaque_texture_span(Pixel* dst_row, i32 start, i32 end, const RasterState& raster, i32 r, i32 g, i32 b,
                                     SpanUv uv) noexcept {
    const i32 count = end - start + 1;
    alignas(kSpanAlignment) std::array<Pixel, kWidth> texels;
    for (i32 i = 0; i < count; ++i) {
        texels[static_cast<usize>(i)] =
            sample_texel<Depth>(raster, static_cast<i32>(uv.u >> kFracBits), static_cast<i32>(uv.v >> kFracBits));
        uv.u += uv.u_dx;
        uv.v += uv.v_dx;
    }
    shade_flat_span(dst_row + start, texels.data(), count, r, g, b, raster.set_mask);
    if (raster.display_mode) {
        const auto offset = static_cast<usize>(dst_row - raster.vram);
        for (i32 i = 0; i < count; ++i)
            if (texels[static_cast<usize>(i)] != 0)
                raster.display_mode[offset + static_cast<usize>(start + i)] = kDisplayModeNormalized;
    }
}

template <i32 Depth, bool Raw, bool Semi, bool Dither, bool Shaded>
inline void draw_horizontal_texture_span(Pixel* dst_row, i32 start, i32 end, const i32* dither_row,
                                         const RasterState& raster, SpanColor color, SpanUv uv) noexcept {
    const i32 check = raster.check_mask;
    const Pixel* background =
        Semi && raster.backdrop ? raster.backdrop->row(static_cast<usize>(dst_row - raster.vram)) : dst_row;
    const i32 v = (static_cast<i32>(uv.v >> kFracBits) & raster.keep_v) | raster.set_v;
    const Pixel* tex_row = raster.vram + (static_cast<usize>((raster.page_y + v) & kYMask) * kWidth);
    for (i32 x = start; x <= end; ++x) {
        Pixel& dest = dst_row[x];
        if (check == 0 || (background[x] & check) == 0) {
            const Pixel texel = sample_texel_row<Depth>(raster, tex_row, static_cast<i32>(uv.u >> kFracBits));
            if (texel != 0) {
                if constexpr (Semi) dest = background[x];
                if (raster.detail)
                    shade_detail<Raw, Semi, Dither>(dest, texel, channel_at<Shaded>(color.r),
                                                    channel_at<Shaded>(color.g), channel_at<Shaded>(color.b),
                                                    dither_at<Dither>(dither_row, x), raster, uv);
                shade_and_store_texel<Raw, Semi, Dither>(dest, texel, channel_at<Shaded>(color.r),
                                                         channel_at<Shaded>(color.g), channel_at<Shaded>(color.b),
                                                         dither_at<Dither>(dither_row, x), raster);
            }
        }
        uv.u += uv.u_dx;
        advance_color<Shaded>(color);
    }
}

template <i32 Depth, bool Raw, bool Semi, bool Dither, bool Shaded>
inline void draw_textured_span(Pixel* dst_row, i32 start, i32 end, const i32* dither_row, const RasterState& raster,
                               SpanColor color, SpanUv uv) noexcept {
    if (uv.v_dx == 0) {
        draw_horizontal_texture_span<Depth, Raw, Semi, Dither, Shaded>(dst_row, start, end, dither_row, raster, color,
                                                                       uv);
        return;
    }
    if constexpr (!Raw && !Semi && !Dither && !Shaded) {
        if (!raster.detail && raster.check_mask == 0) {
            draw_opaque_texture_span<Depth>(dst_row, start, end, raster, static_cast<i32>(color.r),
                                            static_cast<i32>(color.g), static_cast<i32>(color.b), uv);
            return;
        }
    }
    const i32 check = raster.check_mask;
    const Pixel* background =
        Semi && raster.backdrop ? raster.backdrop->row(static_cast<usize>(dst_row - raster.vram)) : dst_row;
    for (i32 x = start; x <= end; ++x) {
        Pixel& dest = dst_row[x];
        if (check == 0 || (background[x] & check) == 0) {
            const Pixel texel =
                sample_texel<Depth>(raster, static_cast<i32>(uv.u >> kFracBits), static_cast<i32>(uv.v >> kFracBits));
            if (texel != 0) {
                if constexpr (Semi) dest = background[x];
                if (raster.detail)
                    shade_detail<Raw, Semi, Dither>(dest, texel, channel_at<Shaded>(color.r),
                                                    channel_at<Shaded>(color.g), channel_at<Shaded>(color.b),
                                                    dither_at<Dither>(dither_row, x), raster, uv);
                shade_and_store_texel<Raw, Semi, Dither>(dest, texel, channel_at<Shaded>(color.r),
                                                         channel_at<Shaded>(color.g), channel_at<Shaded>(color.b),
                                                         dither_at<Dither>(dither_row, x), raster);
            }
        }
        uv.u += uv.u_dx;
        uv.v += uv.v_dx;
        advance_color<Shaded>(color);
    }
}

template <bool Semi>
inline void store_solid_pixel(Pixel& dest, i32 r5, i32 g5, i32 b5, const RasterState& raster) noexcept {
    if constexpr (Semi) {
        const Pixel old_native = dest;
        dest = blend_rgb(raster.blend_mode, old_native, r5, g5, b5, raster.set_mask);
        store_display_blend(dest, old_native, raster, r5, g5, b5);
    } else {
        dest = pack_rgb555(r5, g5, b5, raster.set_mask);
        store_shaded_pixel(dest, raster);
    }
}

template <bool Semi, bool Dither, bool Shaded>
inline void draw_solid_span(Pixel* dst_row, i32 start, i32 end, const i32* dither_row, const RasterState& raster,
                            SpanColor color) noexcept {
    if constexpr (!Semi && !Dither && !Shaded) {
        const Pixel solid =
            pack_rgb555(quantize_channel(static_cast<i32>(color.r)), quantize_channel(static_cast<i32>(color.g)),
                        quantize_channel(static_cast<i32>(color.b)), raster.set_mask);
        write_solid_span(dst_row, start, end, solid, raster);
    } else {
        const i32 check = raster.check_mask;
        for (i32 x = start; x <= end; ++x) {
            Pixel& dest = dst_row[x];
            if (check == 0 || (dest & check) == 0) {
                const i32 d = dither_at<Dither>(dither_row, x);
                const i32 r5 = quantize_channel(channel_at<Shaded>(color.r) + d);
                const i32 g5 = quantize_channel(channel_at<Shaded>(color.g) + d);
                const i32 b5 = quantize_channel(channel_at<Shaded>(color.b) + d);
                shade_solid_detail(dest, Semi, r5, g5, b5, raster);
                store_solid_pixel<Semi>(dest, r5, g5, b5, raster);
            }
            advance_color<Shaded>(color);
        }
    }
}

template <i32 Depth, bool Raw, bool Semi>
inline void draw_textured_row(Pixel* dst_row, i32 x0, i32 x1, const Pixel* tex_row, i32 u, i32 du, bool flip_y,
                              const Attributes& attr, const RasterState& raster) noexcept {
    const i32 check = raster.check_mask;
    for (i32 x = x0; x <= x1; ++x, u += du) {
        Pixel& dest = dst_row[x];
        if (check != 0 && (dest & check) != 0) {
            continue;
        }
        const Pixel texel = sample_texel_row<Depth>(raster, tex_row, u);
        if (texel != 0) {
            if (raster.detail) {
                const auto v = (tex_row - raster.vram) / kWidth - raster.page_y;
                shade_detail<Raw, Semi, false>(
                    dest, texel, attr[0], attr[1], attr[2], 0, raster,
                    {u * kOne + kOne / 2, du * kOne, v * kOne + kOne / 2, 0, 0, flip_y ? -kOne : kOne});
            }
            shade_and_store_texel<Raw, Semi, false>(dest, texel, attr[0], attr[1], attr[2], 0, raster);
        }
    }
}

template <i32 Depth, bool Raw, bool Semi, bool Dither, bool Shaded>
inline void rasterize_textured_triangle(Pixel* vram, const Vertex& a, const Vertex& b, const Vertex& c, i32 area,
                                        const SpanBounds& bounds, const RasterState& raster) noexcept {
    const Plane u_plane = attribute_plane(a, b, c, area, kU);
    const Plane v_plane = attribute_plane(a, b, c, area, kV);
    const ColorPlanes colors = make_color_planes<Shaded>(a, b, c, area);
    EdgeStepper e0 = make_edge_stepper(a, b, bounds.y0);
    EdgeStepper e1 = make_edge_stepper(b, c, bounds.y0);
    EdgeStepper e2 = make_edge_stepper(c, a, bounds.y0);
    for (i32 y = bounds.y0; y <= bounds.y1; ++y) {
        i32 start = bounds.left;
        i32 end = bounds.right;
        e0.clip(start, end);
        e1.clip(start, end);
        e2.clip(start, end);
        if (start <= end) {
            Pixel* dst_row = vram + (static_cast<usize>(y) * kWidth);
            const SpanUv uv{.u = u_plane.base + (u_plane.dx * start) + (u_plane.dy * y),
                            .u_dx = u_plane.dx,
                            .v = v_plane.base + (v_plane.dx * start) + (v_plane.dy * y),
                            .v_dx = v_plane.dx,
                            .u_dy = u_plane.dy,
                            .v_dy = v_plane.dy};
            draw_textured_span<Depth, Raw, Semi, Dither, Shaded>(dst_row, start, end, kDither[y & kDitherMask], raster,
                                                                 span_color_at<Shaded>(colors, a, start, y), uv);
        }
        e0.advance();
        e1.advance();
        e2.advance();
    }
}

template <bool Semi, bool Dither, bool Shaded>
inline void rasterize_solid_triangle(Pixel* vram, const Vertex& a, const Vertex& b, const Vertex& c, i32 area,
                                     const SpanBounds& bounds, const RasterState& raster) noexcept {
    const ColorPlanes colors = make_color_planes<Shaded>(a, b, c, area);
    EdgeStepper e0 = make_edge_stepper(a, b, bounds.y0);
    EdgeStepper e1 = make_edge_stepper(b, c, bounds.y0);
    EdgeStepper e2 = make_edge_stepper(c, a, bounds.y0);
    for (i32 y = bounds.y0; y <= bounds.y1; ++y) {
        i32 start = bounds.left;
        i32 end = bounds.right;
        e0.clip(start, end);
        e1.clip(start, end);
        e2.clip(start, end);
        if (start <= end) {
            Pixel* dst_row = vram + (static_cast<usize>(y) * kWidth);
            draw_solid_span<Semi, Dither, Shaded>(dst_row, start, end, kDither[y & kDitherMask], raster,
                                                  span_color_at<Shaded>(colors, a, start, y));
        }
        e0.advance();
        e1.advance();
        e2.advance();
    }
}

inline void dispatch_textured_triangle(Pixel* vram, const Vertex& a, const Vertex& b, const Vertex& c, i32 area,
                                       const SpanBounds& bounds, const Paint& paint,
                                       const RasterState& raster) noexcept {
    dispatch_depth(raster, [&]<i32 Depth>() {
        const bool effective_raw = paint.raw || (!paint.shaded && !paint.dither && is_neutral_tint(a.attributes));
        if (effective_raw) {
            dispatch_bool(paint.semi, [&]<bool Semi>() {
                rasterize_textured_triangle<Depth, true, Semi, false, false>(vram, a, b, c, area, bounds, raster);
            });
            return;
        }
        dispatch_bool(paint.semi, [&]<bool Semi>() {
            dispatch_bool(paint.dither, [&]<bool Dither>() {
                dispatch_bool(paint.shaded, [&]<bool Shaded>() {
                    rasterize_textured_triangle<Depth, false, Semi, Dither, Shaded>(vram, a, b, c, area, bounds,
                                                                                    raster);
                });
            });
        });
    });
}

inline void dispatch_solid_triangle(Pixel* vram, const Vertex& a, const Vertex& b, const Vertex& c, i32 area,
                                    const SpanBounds& bounds, const Paint& paint, const RasterState& raster) noexcept {
    dispatch_bool(paint.semi, [&]<bool Semi>() {
        dispatch_bool(paint.dither, [&]<bool Dither>() {
            dispatch_bool(paint.shaded, [&]<bool Shaded>() {
                rasterize_solid_triangle<Semi, Dither, Shaded>(vram, a, b, c, area, bounds, raster);
            });
        });
    });
}

} // namespace bof3::video::detail
