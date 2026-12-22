// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#pragma once

#include <bof3/types.hpp>

#include "scanline_spans.hpp"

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
