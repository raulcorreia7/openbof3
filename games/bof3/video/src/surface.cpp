// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#include <bof3/types.hpp>
#include <bof3/video/surface.hpp>

#include "packet_decoder.hpp"
#include "scanline.hpp"

#include <bit>
#include <cstring>

namespace bof3::video {
using namespace detail;
namespace {

[[nodiscard]] constexpr Pixel read_le16(const u8* src) noexcept {
    return static_cast<Pixel>(src[0] | (src[1] << 8));
}
constexpr void write_le16(u8* out, Pixel p) noexcept {
    out[0] = static_cast<u8>(p);
    out[1] = static_cast<u8>(p >> 8);
}

[[nodiscard]] bool fits(Region rect, usize count, u32 bytes) noexcept {
    return rect.w > 0 && rect.w <= kWidth && rect.h > 0 && rect.h <= kHeight &&
           count == static_cast<usize>(rect.w) * static_cast<usize>(rect.h) * bytes;
}

[[nodiscard]] Region wrap(Region r) noexcept {
    r.x &= kXMask;
    r.y &= kYMask;
    return r;
}

constexpr Word rgba_word(Word rgb) noexcept {
    return std::bit_cast<Word>(
        std::array<u8, 4>{static_cast<u8>(rgb >> 16), static_cast<u8>(rgb >> 8), static_cast<u8>(rgb), 255});
}

void store_rgba(u8* out, Word rgba) noexcept {
    std::memcpy(out, &rgba, sizeof rgba);
}

// Two small lookups cover all 32,768 colors without a full-frame conversion cache.
struct ScanoutColors {
    std::array<Word, 32> red{};
    std::array<Word, 1024> green_blue{};

    consteval explicit ScanoutColors(Word (*expand)(Pixel) noexcept) {
        for (u32 i = 0; i < red.size(); ++i) red[i] = rgba_word(expand(static_cast<Pixel>(i)));
        for (u32 i = 0; i < green_blue.size(); ++i)
            green_blue[i] = rgba_word(expand(static_cast<Pixel>(i << kChannelBits)));
    }

    [[nodiscard]] Word operator[](Pixel p) const noexcept {
        return red[p & 31u] | green_blue[(p >> kChannelBits) & 1023u];
    }
};

constexpr ScanoutColors kUploaded{expand_uploaded_rgb};
constexpr ScanoutColors kShaded{expand_shaded_rgb};
constexpr ScanoutColors kDetail{expand_rgb555};

} // namespace

struct Surface::Impl {
    TextureCache textures;
    bool bound{};

    [[nodiscard]] Word display_rgba(usize index) const noexcept {
        const auto mode = display_mode_[index];
        if (mode == kDisplayModeCustom) return rgba_word(display_custom_[index]);
        return (mode == kDisplayModeBitReplicated ? kUploaded : kShaded)[vram_[index]];
    }

    void render_rgb24(Region region, i32 line, u8* row) const noexcept;
    void render_detail(usize index, u8* out, usize stride) const noexcept;

    void clear_region(const Region& rect, u8 r, u8 g, u8 b);
    void upload_region(const Region& rect, const u8* pixels);
    void read_region(const Region& rect, u8* pixels) const;
    void move_region(const Region& rect, u32 x, u32 y);

    void sync_draw_state() noexcept;
    [[nodiscard]] RasterState raster_state(i32 clut) noexcept;
    void plot_line_pixel(i32 x, i32 y, const Attributes& attr, const Paint& paint, const RasterState& raster) noexcept;
    void draw_solid_rectangle(const SpanBounds& b, const Attributes& attr, bool semi, const RasterState& raster);
    void draw_textured_rectangle(const Vertex& origin, const SpanBounds& b, const Paint& paint,
                                 const RasterState& raster);
    void draw_rectangle(Vertex a, i32 w, i32 h, const Paint& paint);
    void draw_triangle(Vertex a, Vertex b, Vertex c, const Paint& paint, const QuadBackdrop* backdrop = nullptr);
    void draw_line(const Vertex& a, const Vertex& b, const Paint& paint);
    void draw_polyline(std::span<const Vertex> points, const Paint& paint);
    void draw_polygon(std::span<const Vertex> corners, const Paint& paint);

    void write_word(i32 x, i32 y, Pixel value) noexcept {
        Pixel& p = vram_[word_offset(x, y)];
        if ((p & check_) == 0) {
            p = static_cast<Pixel>(value | set_);
            if (auto* detail = textures.surface()) detail[word_offset(x, y)].active = false;
        }
    }

    std::array<Pixel, kWidth * kHeight> vram_{};
    std::array<u8, kWidth * kHeight> display_mode_{};
    std::array<DisplayPixel, kWidth * kHeight> display_custom_{};
    QuadBackdrop backdrop_;
    DrawState state{};
    i32 left_ = 0;
    i32 top_ = 0;
    i32 right_ = kXMask;
    i32 bottom_ = kYMask;
    i32 set_ = 0;
    i32 check_ = 0;
    i32 keep_u_ = kColorMax;
    i32 keep_v_ = kColorMax;
    i32 set_u_ = 0;
    i32 set_v_ = 0;
};

void Surface::Impl::sync_draw_state() noexcept {
    left_ = std::max(0, state.left);
    top_ = std::max(0, state.top);
    right_ = std::min(kXMask, state.right);
    bottom_ = std::min(kYMask, state.bottom);
    set_ = state.set_mask ? kMask : 0;
    check_ = state.check_mask ? kMask : 0;
    keep_u_ = static_cast<i32>(state.window & kByteMask);
    keep_v_ = static_cast<i32>((state.window >> kByteBits) & kByteMask);
    set_u_ = static_cast<i32>((state.window >> kHalfShift) & kByteMask);
    set_v_ = static_cast<i32>(state.window >> kTopByteShift);
}

RasterState Surface::Impl::raster_state(i32 clut) noexcept {
    const i32 page = state.page;
    const i32 clut_x = (clut & kClutXMask) * kClutXStep;
    const i32 clut_y = (clut >> kClutYShift) & kYMask;
    const Pixel* clut_row = vram_.data() + (static_cast<usize>(clut_y) * kWidth);
    return {
        .detail = textures.surface(),
        .vram = vram_.data(),
        .display_mode = display_mode_.data(),
        .display_custom = display_custom_.data(),
        .clut_row = clut_row,
        .clut_base = clut_row + clut_x,
        .clut_x = clut_x,
        .page_x = (page & kPageXMask) * kPageXStep,
        .page_y = (page & kPageYBit) != 0 ? kPageYStep : 0,
        .keep_u = keep_u_,
        .keep_v = keep_v_,
        .set_u = set_u_,
        .set_v = set_v_,
        .set_mask = set_,
        .check_mask = check_,
        .blend_mode = (page >> kPageSemiShift) & kTwoBitMask,
        .depth = std::min((page >> kPageDepthShift) & kTwoBitMask, kDepth16),
    };
}

void Surface::Impl::clear_region(const Region& rect, u8 r, u8 g, u8 b) {
    const Pixel color = pack_rgb8(r, g, b);
    if (rect.w <= 0 || rect.h <= 0) {
        return;
    }
    const i32 rx = rect.x & kXMask;
    if (rx + rect.w <= kWidth) {
        for (i32 y = 0; y < rect.h; ++y) {
            Pixel* row = vram_.data() + (static_cast<usize>((rect.y + y) & kYMask) * kWidth);
            std::fill_n(row + rx, rect.w, color);
            std::fill_n(display_mode_.data() + (row - vram_.data()) + rx, rect.w,
                        static_cast<u8>(kDisplayModeNormalized));
            if (auto* detail = textures.surface())
                for (i32 i = 0; i < rect.w; ++i) detail[(row - vram_.data()) + rx + i].active = false;
        }
        return;
    }
    for (i32 y = 0; y < rect.h; ++y) {
        for (i32 x = 0; x < rect.w; ++x) {
            const auto index = word_offset(rect.x + x, rect.y + y);
            vram_[index] = color;
            display_mode_[index] = kDisplayModeNormalized;
            if (auto* detail = textures.surface()) detail[index].active = false;
        }
    }
}

void Surface::Impl::upload_region(const Region& rect, const u8* pixels) {
    const auto* bytes = pixels;
    const i32 rx = rect.x & kXMask;
    if constexpr (std::endian::native == std::endian::little) {
        if (check_ == 0 && set_ == 0 && rect.w > 0 && rx + rect.w <= kWidth) {
            const usize row_bytes = static_cast<usize>(rect.w) * sizeof(Pixel);
            for (i32 y = 0; y < rect.h; ++y, bytes += row_bytes) {
                Pixel* row = vram_.data() + (static_cast<usize>((rect.y + y) & kYMask) * kWidth);
                std::memcpy(row + rx, bytes, row_bytes);
                std::fill_n(display_mode_.data() + (row - vram_.data()) + rx, rect.w,
                            static_cast<u8>(kDisplayModeBitReplicated));
                if (auto* detail = textures.surface())
                    for (i32 i = 0; i < rect.w; ++i) detail[(row - vram_.data()) + rx + i].active = false;
            }
            return;
        }
    }
    for (i32 y = 0; y < rect.h; ++y) {
        for (i32 x = 0; x < rect.w; ++x, bytes += 2) {
            const auto index = word_offset(rect.x + x, rect.y + y);
            Pixel& p = vram_[index];
            if ((p & check_) == 0) {
                p = static_cast<Pixel>(read_le16(bytes) | set_);
                if (auto* detail = textures.surface()) detail[index].active = false;
                display_mode_[index] = kDisplayModeBitReplicated;
            }
        }
    }
}

void Surface::Impl::read_region(const Region& rect, u8* pixels) const {
    auto* bytes = pixels;
    const i32 rx = rect.x & kXMask;
    if constexpr (std::endian::native == std::endian::little) {
        if (rect.w > 0 && rx + rect.w <= kWidth) {
            const usize row_bytes = static_cast<usize>(rect.w) * sizeof(Pixel);
            for (i32 y = 0; y < rect.h; ++y, bytes += row_bytes) {
                const Pixel* row = vram_.data() + (static_cast<usize>((rect.y + y) & kYMask) * kWidth);
                std::memcpy(bytes, row + rx, row_bytes);
            }
            return;
        }
    }
    for (i32 y = 0; y < rect.h; ++y) {
        for (i32 x = 0; x < rect.w; ++x, bytes += 2) {
            write_le16(bytes, vram_[word_offset(rect.x + x, rect.y + y)]);
        }
    }
}

void Surface::Impl::move_region(const Region& rect, u32 x, u32 y) {
    const i32 copy_width = std::min<i32>(rect.w, kWidth);
    const i32 copy_height = std::min<i32>(rect.h, kHeight);
    const i32 sx = rect.x & kXMask;
    const i32 dst_x = static_cast<i32>(x) & kXMask;
    const i32 dst_y = static_cast<i32>(y) & kYMask;
    if (copy_width <= 0 || copy_height <= 0) {
        return;
    }
    if (check_ == 0 && set_ == 0 && sx + copy_width <= kWidth && dst_x + copy_width <= kWidth) {
        const usize row_bytes = static_cast<usize>(copy_width) * sizeof(Pixel);
        for (i32 j = 0; j < copy_height; ++j) {
            const Pixel* src_row = vram_.data() + (static_cast<usize>((rect.y + j) & kYMask) * kWidth) + sx;
            Pixel* dst_row = vram_.data() + (static_cast<usize>((dst_y + j) & kYMask) * kWidth) + dst_x;
            std::memmove(dst_row, src_row, row_bytes);
            const auto src_offset = static_cast<usize>(src_row - vram_.data());
            const auto dst_offset = static_cast<usize>(dst_row - vram_.data());
            const bool custom = std::memchr(display_mode_.data() + src_offset, kDisplayModeCustom,
                                            static_cast<usize>(copy_width)) != nullptr;
            std::memmove(display_mode_.data() + dst_offset, display_mode_.data() + src_offset,
                         static_cast<usize>(copy_width));
            if (custom)
                std::memmove(display_custom_.data() + dst_offset, display_custom_.data() + src_offset,
                             static_cast<usize>(copy_width) * sizeof(DisplayPixel));
            if (auto* detail = textures.surface())
                std::memmove(detail + (dst_row - vram_.data()), detail + (src_row - vram_.data()),
                             static_cast<usize>(copy_width) * sizeof(DetailBlock));
        }
        return;
    }
    auto& blocks = textures.transfer_row;
    std::array<Pixel, kWidth> row{};
    std::array<u8, kWidth> mode_row{};
    std::array<DisplayPixel, kWidth> custom_row{};
    for (i32 j = 0; j < copy_height; ++j) {
        for (i32 i = 0; i < copy_width; ++i) {
            const auto index = word_offset(rect.x + i, rect.y + j);
            row[static_cast<usize>(i)] = vram_[index];
            mode_row[static_cast<usize>(i)] = display_mode_[index];
            if (mode_row[static_cast<usize>(i)] == kDisplayModeCustom)
                custom_row[static_cast<usize>(i)] = display_custom_[index];
            if (auto* detail = textures.surface()) blocks[static_cast<usize>(i)] = detail[index];
        }
        for (i32 i = 0; i < copy_width; ++i) {
            const auto index = word_offset(dst_x + i, dst_y + j);
            if ((vram_[index] & check_) == 0) {
                write_word(dst_x + i, dst_y + j, row[static_cast<usize>(i)]);
                if (auto* detail = textures.surface()) detail[index] = blocks[static_cast<usize>(i)];
                display_mode_[index] = mode_row[static_cast<usize>(i)];
                if (mode_row[static_cast<usize>(i)] == kDisplayModeCustom)
                    display_custom_[index] = custom_row[static_cast<usize>(i)];
            }
        }
    }
}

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

Surface::Surface() : impl_(std::make_unique<Impl>()) {
    impl_->sync_draw_state();
}
Surface::~Surface() = default;

void Surface::reset() noexcept {
    impl_->vram_.fill(0);
    impl_->display_mode_.fill(kDisplayModeNormalized);
    impl_->textures.reset_detail();
    configure({});
}

void Surface::configure(const DrawState& state) noexcept {
    impl_->state = state;
    impl_->state.offset_x = coordinate(static_cast<Word>(state.offset_x));
    impl_->state.offset_y = coordinate(static_cast<Word>(state.offset_y));
    impl_->sync_draw_state();
}

u16 Surface::page() const noexcept {
    return impl_->state.page;
}

void Surface::bind(const TextureSource& source) {
    impl_->textures.bind(source);
    impl_->bound = true;
}

void Surface::unbind() noexcept {
    impl_->textures.bindings = {};
    impl_->bound = false;
}

bool Surface::bound() const noexcept {
    return impl_->bound;
}

usize Surface::draw(std::span<const Word> words) {
    auto packet = decode_primitive(words, impl_->state);
    if (!packet) return 0;
    impl_->state.page = packet->page;
    auto& paint = packet->paint;
    auto& vertices = packet->vertices;
    const auto corners = std::span(vertices).first(packet->vertex_count);
    switch (packet->shape) {
    case Shape::Rectangle:
        impl_->draw_rectangle(vertices.front(), packet->width, packet->height, paint);
        break;
    case Shape::Line:
        impl_->draw_polyline(corners, paint);
        break;
    case Shape::Polygon:
        paint.vertical_gradient = packet->vertex_count == kQuadVertices && paint.shaded && !paint.textured &&
                                  vertices[0].x == vertices[2].x && vertices[1].x == vertices[3].x &&
                                  vertices[0].y == vertices[1].y && vertices[2].y == vertices[3].y &&
                                  vertices[0].attributes == vertices[1].attributes &&
                                  vertices[2].attributes == vertices[3].attributes;
        if (paint.textured && impl_->textures.bindings.resolve) {
            const auto sampling = impl_->raster_state(paint.clut);
            auto candidate = vertices;
            const auto wrapped = std::span(candidate).first(packet->vertex_count);
            unwrap_polygon_uv(wrapped, sampling);
            paint.replacement = impl_->textures.lookup(sampling, polygon_region(wrapped, sampling), true);
            // Only a known texture may change native interpolation.
            if (paint.replacement) vertices = candidate;
        }
        impl_->draw_polygon(corners, paint);
        break;
    }
    return packet->word_count;
}

void Surface::clear(Region rect, u8 r, u8 g, u8 b) noexcept {
    rect.w = std::min(rect.w, kWidth);
    rect.h = std::min(rect.h, kHeight);
    impl_->clear_region(wrap(rect), r, g, b);
}

void Surface::move(Region rect, u32 x, u32 y) noexcept {
    impl_->move_region(wrap(rect), x, y);
}

bool Surface::upload(Region rect, std::span<const u8> bytes) noexcept {
    if (!fits(rect, bytes.size(), 2)) return false;
    impl_->upload_region(wrap(rect), bytes.data());
    return true;
}

bool Surface::read(Region rect, std::span<u8> bytes) const noexcept {
    if (!fits(rect, bytes.size(), 2)) return false;
    impl_->read_region(wrap(rect), bytes.data());
    return true;
}

bool Surface::restore(std::span<const u8> bytes) noexcept {
    if (bytes.size() != native_bytes) return false;
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(impl_->vram_.data(), bytes.data(), bytes.size());
    } else {
        for (usize i = 0; i < impl_->vram_.size(); ++i) impl_->vram_[i] = read_le16(bytes.data() + i * 2);
    }
    impl_->display_mode_.fill(kDisplayModeBitReplicated);
    impl_->textures.reset_detail();
    return true;
}

u32 Surface::scale(DisplayFormat format) const noexcept {
    return format == DisplayFormat::Rgb24 || impl_->textures.detail.empty() ? 1u : 4u;
}

void Surface::Impl::render_rgb24(Region region, i32 line, u8* row) const noexcept {
    // Two pixels share the middle word. Each word wraps on this scanline.
    i32 from = region.x;
    for (i32 x = 0; x < region.w; x += 2, from += kRgb24Bytes, row += 8) {
        const auto middle = vram_[word_offset(from + 1, line)];
        write_le16(row, vram_[word_offset(from, line)]);
        row[2] = static_cast<u8>(middle);
        row[3] = 255;
        if (x + 1 == region.w) break;
        row[4] = static_cast<u8>(middle >> 8);
        write_le16(row + 5, vram_[word_offset(from + 2, line)]);
        row[7] = 255;
    }
}

void Surface::Impl::render_detail(usize index, u8* out, usize stride) const noexcept {
    const auto& block = textures.detail[index];
    if (!block.active) {
        const auto pixel = display_rgba(index);
        const std::array row{pixel, pixel, pixel, pixel};
        for (u32 y = 0; y < 4; ++y) std::memcpy(out + y * stride, row.data(), row.size() * sizeof pixel);
        return;
    }
    for (u32 y = 0; y < 4; ++y) {
        const Pixel* src = block.pixels.data() + y * 4;
        for (u32 x = 0; x < 4; ++x) store_rgba(out + y * stride + x * 4, kDetail[src[x]]);
    }
}

bool Surface::render(const View& view, std::span<u8> rgba) const noexcept {
    const auto region = wrap(view.area);
    const auto factor = scale(view.format);
    if (!fits(region, rgba.size(), 4 * factor * factor)) return false;
    if (!view.enabled) {
        for (usize i = 0; i < rgba.size(); i += 4) store_rgba(rgba.data() + i, rgba_word(0));
        return true;
    }

    const auto stride = static_cast<usize>(region.w) * factor * 4;
    for (i32 y = 0; y < region.h; ++y) {
        auto* row = rgba.data() + static_cast<usize>(y) * stride * factor;
        const i32 line = region.y + y;
        if (view.format == DisplayFormat::Rgb24) {
            impl_->render_rgb24(region, line, row);
        } else if (factor == 1) {
            for (i32 x = 0; x < region.w; ++x)
                store_rgba(row + x * 4, impl_->display_rgba(word_offset(region.x + x, line)));
        } else {
            for (i32 x = 0; x < region.w; ++x)
                impl_->render_detail(word_offset(region.x + x, line), row + x * 16, stride);
        }
    }
    return true;
}

} // namespace bof3::video
