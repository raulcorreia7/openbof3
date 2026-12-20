// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#include <bof3/video/surface.hpp>

#include "packet_decoder.hpp"
#include "scanline.hpp"

namespace bof3::video {
using namespace detail;
namespace {

[[nodiscard]] constexpr Pixel read_le16(const std::uint8_t* src) noexcept {
    return static_cast<Pixel>(src[0] | (src[1] << 8));
}
constexpr void write_le16(std::uint8_t* out, Pixel p) noexcept {
    out[0] = static_cast<std::uint8_t>(p);
    out[1] = static_cast<std::uint8_t>(p >> 8);
}

[[nodiscard]] bool fits(Region rect, std::size_t count, unsigned bytes) noexcept {
    return rect.w > 0 && rect.w <= kWidth && rect.h > 0 && rect.h <= kHeight &&
           count == static_cast<std::size_t>(rect.w) * static_cast<std::size_t>(rect.h) * bytes;
}

[[nodiscard]] Region wrap(Region r) noexcept {
    r.x &= kXMask;
    r.y &= kYMask;
    return r;
}

void pixel_rgba8(std::uint8_t* out, Word color) noexcept {
    out[0] = static_cast<std::uint8_t>(color >> 16);
    out[1] = static_cast<std::uint8_t>(color >> 8);
    out[2] = static_cast<std::uint8_t>(color);
    out[3] = 255;
}

} // namespace

struct Surface::Impl {
    TextureCache textures;
    bool bound{};
    Word display_pixel(std::size_t index) const noexcept {
        const auto mode = display_mode_[index];
        if (mode == kDisplayModeCustom) return display_custom_[index];
        return mode == kDisplayModeBitReplicated ? expand_uploaded_rgb(vram_[index]) : expand_shaded_rgb(vram_[index]);
    }
    void clear_region(const Region& rect, std::uint8_t r, std::uint8_t g, std::uint8_t b);
    void upload_region(const Region& rect, const std::uint8_t* pixels);
    void read_region(const Region& rect, std::uint8_t* pixels) const;
    void move_region(const Region& rect, unsigned x, unsigned y);

    void sync_draw_state() noexcept;
    [[nodiscard]] RasterState raster_state(int clut) noexcept;
    void plot_line_pixel(int x, int y, const Attributes& attr, const Paint& paint, const RasterState& raster) noexcept;
    void draw_solid_rectangle(const SpanBounds& b, const Attributes& attr, bool semi, const RasterState& raster);
    void draw_textured_rectangle(const Vertex& origin, const SpanBounds& b, const Paint& paint,
                                 const RasterState& raster);
    void draw_rectangle(Vertex a, int w, int h, const Paint& paint);
    void draw_triangle(Vertex a, Vertex b, Vertex c, const Paint& paint, const QuadBackdrop* backdrop = nullptr);
    void draw_line(const Vertex& a, const Vertex& b, const Paint& paint);
    void draw_polyline(std::span<const Vertex> points, const Paint& paint);
    void draw_polygon(std::span<const Vertex> corners, const Paint& paint);

    void write_word(int x, int y, Pixel value) noexcept {
        Pixel& p = vram_[word_offset(x, y)];
        if ((p & check_) == 0) {
            p = static_cast<Pixel>(value | set_);
            if (auto* detail = textures.surface()) detail[word_offset(x, y)].active = false;
        }
    }

    std::array<Pixel, kWidth * kHeight> vram_{};
    std::array<std::uint8_t, kWidth * kHeight> display_mode_{};
    std::array<DisplayPixel, kWidth * kHeight> display_custom_{};
    QuadBackdrop backdrop_;
    DrawState state{};
    int left_ = 0;
    int top_ = 0;
    int right_ = kXMask;
    int bottom_ = kYMask;
    int set_ = 0;
    int check_ = 0;
    int keep_u_ = kColorMax;
    int keep_v_ = kColorMax;
    int set_u_ = 0;
    int set_v_ = 0;
};

void Surface::Impl::sync_draw_state() noexcept {
    left_ = std::max(0, state.left);
    top_ = std::max(0, state.top);
    right_ = std::min(kXMask, state.right);
    bottom_ = std::min(kYMask, state.bottom);
    set_ = state.set_mask ? kMask : 0;
    check_ = state.check_mask ? kMask : 0;
    keep_u_ = static_cast<int>(state.window & kByteMask);
    keep_v_ = static_cast<int>((state.window >> kByteBits) & kByteMask);
    set_u_ = static_cast<int>((state.window >> kHalfShift) & kByteMask);
    set_v_ = static_cast<int>(state.window >> kTopByteShift);
}

RasterState Surface::Impl::raster_state(int clut) noexcept {
    const int page = state.page;
    const int clut_x = (clut & kClutXMask) * kClutXStep;
    const int clut_y = (clut >> kClutYShift) & kYMask;
    const Pixel* clut_row = vram_.data() + (static_cast<std::size_t>(clut_y) * kWidth);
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

void Surface::Impl::clear_region(const Region& rect, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    const Pixel color = pack_rgb8(r, g, b);
    if (rect.w <= 0 || rect.h <= 0) {
        return;
    }
    const int rx = rect.x & kXMask;
    if (rx + rect.w <= kWidth) {
        for (int y = 0; y < rect.h; ++y) {
            Pixel* row = vram_.data() + (static_cast<std::size_t>((rect.y + y) & kYMask) * kWidth);
            std::fill_n(row + rx, rect.w, color);
            std::fill_n(display_mode_.data() + (row - vram_.data()) + rx, rect.w,
                        static_cast<std::uint8_t>(kDisplayModeNormalized));
            if (auto* detail = textures.surface())
                for (int i = 0; i < rect.w; ++i) detail[(row - vram_.data()) + rx + i].active = false;
        }
        return;
    }
    for (int y = 0; y < rect.h; ++y) {
        for (int x = 0; x < rect.w; ++x) {
            const auto index = word_offset(rect.x + x, rect.y + y);
            vram_[index] = color;
            display_mode_[index] = kDisplayModeNormalized;
            if (auto* detail = textures.surface()) detail[index].active = false;
        }
    }
}

void Surface::Impl::upload_region(const Region& rect, const std::uint8_t* pixels) {
    const auto* bytes = pixels;
    const int rx = rect.x & kXMask;
    if constexpr (std::endian::native == std::endian::little) {
        if (check_ == 0 && set_ == 0 && rect.w > 0 && rx + rect.w <= kWidth) {
            const std::size_t row_bytes = static_cast<std::size_t>(rect.w) * sizeof(Pixel);
            for (int y = 0; y < rect.h; ++y, bytes += row_bytes) {
                Pixel* row = vram_.data() + (static_cast<std::size_t>((rect.y + y) & kYMask) * kWidth);
                std::memcpy(row + rx, bytes, row_bytes);
                std::fill_n(display_mode_.data() + (row - vram_.data()) + rx, rect.w,
                            static_cast<std::uint8_t>(kDisplayModeBitReplicated));
                if (auto* detail = textures.surface())
                    for (int i = 0; i < rect.w; ++i) detail[(row - vram_.data()) + rx + i].active = false;
            }
            return;
        }
    }
    for (int y = 0; y < rect.h; ++y) {
        for (int x = 0; x < rect.w; ++x, bytes += 2) {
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

void Surface::Impl::read_region(const Region& rect, std::uint8_t* pixels) const {
    auto* bytes = pixels;
    const int rx = rect.x & kXMask;
    if constexpr (std::endian::native == std::endian::little) {
        if (rect.w > 0 && rx + rect.w <= kWidth) {
            const std::size_t row_bytes = static_cast<std::size_t>(rect.w) * sizeof(Pixel);
            for (int y = 0; y < rect.h; ++y, bytes += row_bytes) {
                const Pixel* row = vram_.data() + (static_cast<std::size_t>((rect.y + y) & kYMask) * kWidth);
                std::memcpy(bytes, row + rx, row_bytes);
            }
            return;
        }
    }
    for (int y = 0; y < rect.h; ++y) {
        for (int x = 0; x < rect.w; ++x, bytes += 2) {
            write_le16(bytes, vram_[word_offset(rect.x + x, rect.y + y)]);
        }
    }
}

void Surface::Impl::move_region(const Region& rect, unsigned x, unsigned y) {
    const int copy_width = std::min<int>(rect.w, kWidth);
    const int copy_height = std::min<int>(rect.h, kHeight);
    const int sx = rect.x & kXMask;
    const int dst_x = static_cast<int>(x) & kXMask;
    const int dst_y = static_cast<int>(y) & kYMask;
    if (copy_width <= 0 || copy_height <= 0) {
        return;
    }
    if (check_ == 0 && set_ == 0 && sx + copy_width <= kWidth && dst_x + copy_width <= kWidth) {
        const std::size_t row_bytes = static_cast<std::size_t>(copy_width) * sizeof(Pixel);
        for (int j = 0; j < copy_height; ++j) {
            const Pixel* src_row = vram_.data() + (static_cast<std::size_t>((rect.y + j) & kYMask) * kWidth) + sx;
            Pixel* dst_row = vram_.data() + (static_cast<std::size_t>((dst_y + j) & kYMask) * kWidth) + dst_x;
            std::memmove(dst_row, src_row, row_bytes);
            const auto src_offset = static_cast<std::size_t>(src_row - vram_.data());
            const auto dst_offset = static_cast<std::size_t>(dst_row - vram_.data());
            const bool custom = std::memchr(display_mode_.data() + src_offset, kDisplayModeCustom,
                                            static_cast<std::size_t>(copy_width)) != nullptr;
            std::memmove(display_mode_.data() + dst_offset, display_mode_.data() + src_offset,
                         static_cast<std::size_t>(copy_width));
            if (custom)
                std::memmove(display_custom_.data() + dst_offset, display_custom_.data() + src_offset,
                             static_cast<std::size_t>(copy_width) * sizeof(DisplayPixel));
            if (auto* detail = textures.surface())
                std::memmove(detail + (dst_row - vram_.data()), detail + (src_row - vram_.data()),
                             static_cast<std::size_t>(copy_width) * sizeof(DetailBlock));
        }
        return;
    }
    auto& blocks = textures.transfer_row;
    std::array<Pixel, kWidth> row{};
    std::array<std::uint8_t, kWidth> mode_row{};
    std::array<DisplayPixel, kWidth> custom_row{};
    for (int j = 0; j < copy_height; ++j) {
        for (int i = 0; i < copy_width; ++i) {
            const auto index = word_offset(rect.x + i, rect.y + j);
            row[static_cast<std::size_t>(i)] = vram_[index];
            mode_row[static_cast<std::size_t>(i)] = display_mode_[index];
            if (mode_row[static_cast<std::size_t>(i)] == kDisplayModeCustom)
                custom_row[static_cast<std::size_t>(i)] = display_custom_[index];
            if (auto* detail = textures.surface()) blocks[static_cast<std::size_t>(i)] = detail[index];
        }
        for (int i = 0; i < copy_width; ++i) {
            const auto index = word_offset(dst_x + i, dst_y + j);
            if ((vram_[index] & check_) == 0) {
                write_word(dst_x + i, dst_y + j, row[static_cast<std::size_t>(i)]);
                if (auto* detail = textures.surface()) detail[index] = blocks[static_cast<std::size_t>(i)];
                display_mode_[index] = mode_row[static_cast<std::size_t>(i)];
                if (mode_row[static_cast<std::size_t>(i)] == kDisplayModeCustom)
                    display_custom_[index] = custom_row[static_cast<std::size_t>(i)];
            }
        }
    }
}

void Surface::Impl::plot_line_pixel(int x, int y, const Attributes& attr, const Paint& paint,
                                    const RasterState& raster) noexcept {
    Pixel& dest = vram_[word_offset(x, y)];
    if ((dest & raster.check_mask) != 0) {
        return;
    }
    const int dither = paint.dither ? kDither[y & kDitherMask][x & kDitherMask] : 0;
    const int r5 = quantize_channel(attr[0] + dither);
    const int g5 = quantize_channel(attr[1] + dither);
    const int b5 = quantize_channel(attr[2] + dither);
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
    const int r5 = quantize_channel(attr[0]);
    const int g5 = quantize_channel(attr[1]);
    const int b5 = quantize_channel(attr[2]);
    if (!semi) {
        const Pixel solid = pack_rgb555(r5, g5, b5, raster.set_mask);
        for (int y = b.y0; y <= b.y1; ++y) {
            Pixel* dst_row = vram_.data() + (static_cast<std::size_t>(y) * kWidth);
            write_solid_span(dst_row, b.left, b.right, solid, raster);
        }
        return;
    }
    for (int y = b.y0; y <= b.y1; ++y) {
        Pixel* dst_row = vram_.data() + (static_cast<std::size_t>(y) * kWidth);
        for (int x = b.left; x <= b.right; ++x) {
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
    const int du = state.flip_x ? -1 : 1;
    const int u0 = origin.attributes[kU] + (state.flip_x ? (1 + origin.x - b.left) : (b.left - origin.x));
    const bool flip_y = state.flip_y;
    const bool effective_raw = paint.raw || is_neutral_tint(origin.attributes);
    dispatch_depth(raster, [&]<int Depth>() {
        dispatch_bool(effective_raw, [&]<bool Raw>() {
            dispatch_bool(paint.semi, [&]<bool Semi>() {
                for (int y = b.y0; y <= b.y1; ++y) {
                    const int v_raw = origin.attributes[kV] + (flip_y ? (origin.y - y) : (y - origin.y));
                    const int v = (v_raw & raster.keep_v) | raster.set_v;
                    const Pixel* tex_row =
                        vram_.data() + (static_cast<std::size_t>((raster.page_y + v) & kYMask) * kWidth);
                    Pixel* dst_row = vram_.data() + (static_cast<std::size_t>(y) * kWidth);
                    draw_textured_row<Depth, Raw, Semi>(dst_row, b.left, b.right, tex_row, u0, du, flip_y,
                                                        origin.attributes, raster);
                }
            });
        });
    });
}

void Surface::Impl::draw_rectangle(Vertex a, int w, int h, const Paint& paint) {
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
        const int u = a.attributes[kU] + (state.flip_x ? 2 - w : 0);
        const int v = a.attributes[kV] - (state.flip_y ? h - 1 : 0);
        raster.replacement = textures.lookup(raster, {u, v, w, h});
    }
    draw_textured_rectangle(a, b, paint, raster);
}

void Surface::Impl::draw_triangle(Vertex a, Vertex b, Vertex c, const Paint& paint, const QuadBackdrop* backdrop) {
    const int left = std::min({a.x, b.x, c.x});
    const int right = std::max({a.x, b.x, c.x});
    const int top = std::min({a.y, b.y, c.y});
    const int bottom = std::max({a.y, b.y, c.y});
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
    const int area = orient_triangle(a, b, c);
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
    const int dx = b.x - a.x;
    const int dy = b.y - a.y;
    if (std::abs(dx) >= kWidth || std::abs(dy) >= kHeight) {
        return;
    }
    const int steps = std::max(std::abs(dx), std::abs(dy));
    const std::int64_t step_x = line_step(dx, steps);
    const std::int64_t step_y = line_step(dy, steps);
    const std::int64_t bias_y = dy < 0 ? kLineBias : 0;
    RasterState raster = raster_state(paint.clut);
    prepare_blend(raster, paint);
    for (int i = 0; i <= steps; ++i) {
        const int x = a.x + static_cast<int>(((step_x * i) + kLineHalf - kLineBias) >> kLineFracBits);
        const int y = a.y + static_cast<int>(((step_y * i) + kLineHalf - bias_y) >> kLineFracBits);
        if (x < left_ || x > right_ || y < top_ || y > bottom_) {
            continue;
        }
        auto attr = a.attributes;
        for (std::size_t j = 0; j < kColorChannels; ++j) {
            const auto gradient = (b.attributes[j] - attr[j]) * kLineOne / std::max(1, steps);
            attr[j] += static_cast<int>(((gradient * i) + kLineHalf) >> kLineFracBits);
        }
        plot_line_pixel(x, y, attr, paint, raster);
    }
}

void Surface::Impl::draw_polyline(std::span<const Vertex> points, const Paint& paint) {
    for (std::size_t i = 1; i < points.size(); ++i) {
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

std::uint16_t Surface::page() const noexcept {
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

std::size_t Surface::draw(std::span<const Word> words) {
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

void Surface::clear(Region rect, std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept {
    rect.w = std::min(rect.w, kWidth);
    rect.h = std::min(rect.h, kHeight);
    impl_->clear_region(wrap(rect), r, g, b);
}

void Surface::move(Region rect, unsigned x, unsigned y) noexcept {
    impl_->move_region(wrap(rect), x, y);
}

bool Surface::upload(Region rect, std::span<const std::uint8_t> bytes) noexcept {
    if (!fits(rect, bytes.size(), 2)) return false;
    impl_->upload_region(wrap(rect), bytes.data());
    return true;
}

bool Surface::read(Region rect, std::span<std::uint8_t> bytes) const noexcept {
    if (!fits(rect, bytes.size(), 2)) return false;
    impl_->read_region(wrap(rect), bytes.data());
    return true;
}

bool Surface::restore(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() != native_bytes) return false;
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(impl_->vram_.data(), bytes.data(), bytes.size());
    } else {
        for (std::size_t i = 0; i < impl_->vram_.size(); ++i) impl_->vram_[i] = read_le16(bytes.data() + i * 2);
    }
    impl_->display_mode_.fill(kDisplayModeBitReplicated);
    impl_->textures.reset_detail();
    return true;
}

unsigned Surface::scale(DisplayFormat format) const noexcept {
    return format == DisplayFormat::Rgb24 || impl_->textures.detail.empty() ? 1u : 4u;
}

bool Surface::render(const View& view, std::span<std::uint8_t> rgba) const noexcept {
    const auto region = wrap(view.area);
    const auto factor = scale(view.format);
    if (!fits(region, rgba.size(), 4 * factor * factor)) return false;
    if (!view.enabled) {
        for (std::size_t i = 0; i < rgba.size(); i += 4) pixel_rgba8(rgba.data() + i, 0);
        return true;
    }

    const auto stride = static_cast<std::size_t>(region.w) * factor * 4;
    for (int y = 0; y < region.h; ++y) {
        auto* row = rgba.data() + static_cast<std::size_t>(y) * stride * factor;
        const int line = region.y + y;
        if (view.format == DisplayFormat::Rgb24) {
            for (int x = 0; x < region.w; ++x) {
                for (int channel = 0; channel < kRgb24Bytes; ++channel) {
                    const int pos = x * kRgb24Bytes + channel;
                    const auto word = impl_->vram_[word_offset(region.x + pos / 2, line)];
                    row[channel] = static_cast<std::uint8_t>(word >> ((pos & 1) * 8));
                }
                row[3] = 255;
                row += 4;
            }
        } else if (factor == 1) {
            for (int x = 0; x < region.w; ++x)
                pixel_rgba8(row + x * 4, impl_->display_pixel(word_offset(region.x + x, line)));
        } else {
            for (int x = 0; x < region.w; ++x) {
                const auto index = word_offset(region.x + x, line);
                const auto& block = impl_->textures.detail[index];
                auto* out = row + x * 16;
                if (block.active) {
                    for (unsigned dy = 0; dy < 4; ++dy)
                        for (unsigned dx = 0; dx < 4; ++dx)
                            pixel_rgba8(out + dy * stride + dx * 4, expand_rgb555(block.pixels[dy * 4 + dx]));
                } else {
                    // Without a replacement each covered sample retains the original display precision.
                    std::array<std::uint8_t, 4> pixel{};
                    pixel_rgba8(pixel.data(), impl_->display_pixel(index));
                    const std::array repeated{pixel, pixel, pixel, pixel};
                    for (unsigned dy = 0; dy < 4; ++dy) std::memcpy(out + dy * stride, repeated.data(), 16);
                }
            }
        }
    }
    return true;
}

} // namespace bof3::video
