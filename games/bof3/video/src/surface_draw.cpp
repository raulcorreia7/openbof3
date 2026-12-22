// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#include "surface_impl.hpp"

namespace bof3::video {
using namespace detail;

void Surface::Impl::plot_line_pixel(i32 x, i32 y, const Attributes& attr, const Paint& paint,
                                    const RasterState& raster) noexcept {
    Pixel& dest = vram_[word_offset(x, y)];
    if ((dest & raster.check_mask) != 0) {
        return;
    }
    const i32 dither = paint.dither ? kDither[y & kDitherMask][x & kDitherMask] : 0;
    const i32 r5 = quantize_channel(attr[0] + dither);
    const i32 g5 = quantize_channel(attr[1] + dither);
    const i32 b5 = quantize_channel(attr[2] + dither);
    shade_solid_detail(dest, paint.semi, r5, g5, b5, raster);
    const Pixel old_native = dest;
    if (paint.semi) {
        dest = blend_rgb(raster.blend_mode, old_native, r5, g5, b5, raster.set_mask);
        store_display_blend(dest, old_native, raster, r5, g5, b5);
    } else {
        dest = pack_rgb555(r5, g5, b5, raster.set_mask);
        store_shaded_pixel(dest, raster);
    }
}

void Surface::Impl::draw_solid_rectangle(const SpanBounds& b, const Attributes& attr, bool semi,
                                         const RasterState& raster) {
    const i32 r5 = quantize_channel(attr[0]);
    const i32 g5 = quantize_channel(attr[1]);
    const i32 b5 = quantize_channel(attr[2]);
    if (!semi) {
        const Pixel solid = pack_rgb555(r5, g5, b5, raster.set_mask);
        for (i32 y = b.y0; y <= b.y1; ++y) {
            Pixel* dst_row = vram_.data() + (static_cast<usize>(y) * kWidth);
            write_solid_span(dst_row, b.left, b.right, solid, raster);
        }
        return;
    }
    for (i32 y = b.y0; y <= b.y1; ++y) {
        Pixel* dst_row = vram_.data() + (static_cast<usize>(y) * kWidth);
        for (i32 x = b.left; x <= b.right; ++x) {
            if (raster.check_mask == 0 || (dst_row[x] & raster.check_mask) == 0) {
                shade_solid_detail(dst_row[x], true, r5, g5, b5, raster);
                const Pixel old_native = dst_row[x];
                dst_row[x] = blend_rgb(raster.blend_mode, old_native, r5, g5, b5, raster.set_mask);
                store_display_blend(dst_row[x], old_native, raster, r5, g5, b5);
            }
        }
    }
}

void Surface::Impl::draw_textured_rectangle(const Vertex& origin, const SpanBounds& b, const Paint& paint,
                                            const RasterState& raster) {
    const i32 du = state.flip_x ? -1 : 1;
    const i32 u0 = origin.attributes[kU] + (state.flip_x ? (1 + origin.x - b.left) : (b.left - origin.x));
    const bool flip_y = state.flip_y;
    const bool effective_raw = paint.raw || is_neutral_tint(origin.attributes);
    dispatch_depth(raster, [&]<i32 Depth>() {
        dispatch_bool(effective_raw, [&]<bool Raw>() {
            dispatch_bool(paint.semi, [&]<bool Semi>() {
                for (i32 y = b.y0; y <= b.y1; ++y) {
                    const i32 v_raw = origin.attributes[kV] + (flip_y ? (origin.y - y) : (y - origin.y));
                    const i32 v = (v_raw & raster.keep_v) | raster.set_v;
                    const Pixel* tex_row = vram_.data() + (static_cast<usize>((raster.page_y + v) & kYMask) * kWidth);
                    Pixel* dst_row = vram_.data() + (static_cast<usize>(y) * kWidth);
                    draw_textured_row<Depth, Raw, Semi>(dst_row, b.left, b.right, tex_row, u0, du, flip_y,
                                                        origin.attributes, raster);
                }
            });
        });
    });
}

void Surface::Impl::draw_rectangle(Vertex a, i32 w, i32 h, const Paint& paint) {
    const SpanBounds b{.y0 = std::max(a.y, top_),
                       .y1 = std::min(bottom_, a.y + h - 1),
                       .left = std::max(a.x, left_),
                       .right = std::min(right_, a.x + w - 1)};
    if (b.y0 > b.y1 || b.left > b.right) {
        return;
    }
    RasterState raster = raster_state(paint.clut);
    prepare_blend(raster, paint);
    if (!paint.textured) {
        draw_solid_rectangle(b, a.attributes, paint.semi, raster);
        return;
    }
    if (textures.bindings.resolve) {
        // draw_textured_rectangle starts a flipped column at u+1 and steps down.
        const i32 u = a.attributes[kU] + (state.flip_x ? 2 - w : 0);
        const i32 v = a.attributes[kV] - (state.flip_y ? h - 1 : 0);
        raster.replacement = textures.lookup(raster, {u, v, w, h});
    }
    draw_textured_rectangle(a, b, paint, raster);
}

void Surface::Impl::draw_triangle(Vertex a, Vertex b, Vertex c, const Paint& paint, const QuadBackdrop* backdrop) {
    const i32 left = std::min({a.x, b.x, c.x});
    const i32 right = std::max({a.x, b.x, c.x});
    const i32 top = std::min({a.y, b.y, c.y});
    const i32 bottom = std::max({a.y, b.y, c.y});
    if (right - left >= kWidth || bottom - top >= kHeight) {
        return;
    }
    const SpanBounds bounds{.y0 = std::max(top, top_),
                            .y1 = std::min(bottom, bottom_),
                            .left = std::max(left, left_),
                            .right = std::min(right, right_)};
    if (bounds.y0 > bounds.y1 || bounds.left > bounds.right) {
        return;
    }
    const i32 area = orient_triangle(a, b, c);
    if (area == 0) {
        return;
    }
    RasterState raster = raster_state(paint.clut);
    raster.backdrop = backdrop;
    raster.replacement = paint.replacement;
    prepare_blend(raster, paint);
    if (paint.textured) {
        dispatch_textured_triangle(vram_.data(), a, b, c, area, bounds, paint, raster);
        return;
    }
    if (paint.vertical_gradient && a.y != bottom) {
        // Rotate to the lower edge without changing winding or coverage.
        std::swap(a, b.y == bottom ? b : c);
        std::swap(b, c);
    }
    dispatch_solid_triangle(vram_.data(), a, b, c, area, bounds, paint, raster);
}

void Surface::Impl::draw_line(const Vertex& a, const Vertex& b, const Paint& paint) {
    const i32 dx = b.x - a.x;
    const i32 dy = b.y - a.y;
    if (std::abs(dx) >= kWidth || std::abs(dy) >= kHeight) {
        return;
    }
    const i32 steps = std::max(std::abs(dx), std::abs(dy));
    const i64 step_x = line_step(dx, steps);
    const i64 step_y = line_step(dy, steps);
    const i64 bias_y = dy < 0 ? kLineBias : 0;
    RasterState raster = raster_state(paint.clut);
    prepare_blend(raster, paint);
    for (i32 i = 0; i <= steps; ++i) {
        const i32 x = a.x + static_cast<i32>(((step_x * i) + kLineHalf - kLineBias) >> kLineFracBits);
        const i32 y = a.y + static_cast<i32>(((step_y * i) + kLineHalf - bias_y) >> kLineFracBits);
        if (x < left_ || x > right_ || y < top_ || y > bottom_) {
            continue;
        }
        auto attr = a.attributes;
        for (usize j = 0; j < kColorChannels; ++j) {
            const auto gradient = (b.attributes[j] - attr[j]) * kLineOne / std::max(1, steps);
            attr[j] += static_cast<i32>(((gradient * i) + kLineHalf) >> kLineFracBits);
        }
        plot_line_pixel(x, y, attr, paint, raster);
    }
}

void Surface::Impl::draw_polyline(std::span<const Vertex> points, const Paint& paint) {
    for (usize i = 1; i < points.size(); ++i) {
        draw_line(points[i - 1], points[i], paint);
    }
}

void Surface::Impl::draw_polygon(std::span<const Vertex> corners, const Paint& paint) {
    const bool folded =
        backdrop_.capture(corners, paint, vram_.data(), {top_, bottom_, left_, right_}, textures.surface());
    Paint quad_paint = paint;
    quad_paint.software_blend = folded;
    draw_triangle(corners[0], corners[1], corners[2], quad_paint);
    if (corners.size() == kQuadVertices) {
        draw_triangle(corners[1], corners[2], corners.back(), quad_paint, folded ? &backdrop_ : nullptr);
    }
}

} // namespace bof3::video
