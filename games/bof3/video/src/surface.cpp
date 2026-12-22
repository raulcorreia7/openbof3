// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#include <bof3/types.hpp>
#include <bof3/video/surface.hpp>

#include "packet_decoder.hpp"
#include "surface_impl.hpp"

namespace bof3::video {
using namespace detail;
namespace {

[[nodiscard]] bool is_vertical_gradient_quad(std::span<const Vertex> corners, const Paint& paint) noexcept {
    return corners.size() == kQuadVertices && paint.shaded && !paint.textured && corners[0].x == corners[2].x &&
           corners[1].x == corners[3].x && corners[0].y == corners[1].y && corners[2].y == corners[3].y &&
           corners[0].attributes == corners[1].attributes && corners[2].attributes == corners[3].attributes;
}

} // namespace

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
    const auto corners = std::span(packet->vertices).first(packet->vertex_count);
    switch (packet->shape) {
    case Shape::Rectangle:
        impl_->draw_rectangle(packet->vertices.front(), packet->width, packet->height, packet->paint);
        break;
    case Shape::Line:
        impl_->draw_polyline(corners, packet->paint);
        break;
    case Shape::Polygon: {
        auto& paint = packet->paint;
        auto& vertices = packet->vertices;
        paint.vertical_gradient = is_vertical_gradient_quad(corners, paint);
        if (paint.textured && impl_->textures.bindings.resolve) {
            const auto sampling = impl_->raster_state(paint.clut);
            auto candidate = vertices;
            const auto wrapped = std::span(candidate).first(packet->vertex_count);
            unwrap_polygon_uv(wrapped, sampling);
            paint.replacement = impl_->textures.lookup(sampling, polygon_region(wrapped, sampling), true);
            // Only a known texture may change native interpolation.
            if (paint.replacement) vertices = candidate;
        }
        impl_->draw_polygon(std::span(vertices).first(packet->vertex_count), paint);
        break;
    }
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
