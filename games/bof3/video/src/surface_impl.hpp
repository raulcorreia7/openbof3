// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#pragma once

#include <bof3/types.hpp>
#include <bof3/video/surface.hpp>

#include "scanline.hpp"

#include <bit>
#include <cstring>

namespace bof3::video {
namespace detail {

[[nodiscard]] constexpr Pixel read_le16(const u8* src) noexcept {
    return static_cast<Pixel>(src[0] | (src[1] << 8));
}
constexpr void write_le16(u8* out, Pixel p) noexcept {
    out[0] = static_cast<u8>(p);
    out[1] = static_cast<u8>(p >> 8);
}

[[nodiscard]] inline bool fits(Region rect, usize count, u32 bytes) noexcept {
    return rect.w > 0 && rect.w <= kWidth && rect.h > 0 && rect.h <= kHeight &&
           count == static_cast<usize>(rect.w) * static_cast<usize>(rect.h) * bytes;
}

[[nodiscard]] inline Region wrap(Region r) noexcept {
    r.x &= kXMask;
    r.y &= kYMask;
    return r;
}

constexpr Word rgba_word(Word rgb) noexcept {
    return std::bit_cast<Word>(
        std::array<u8, 4>{static_cast<u8>(rgb >> 16), static_cast<u8>(rgb >> 8), static_cast<u8>(rgb), 255});
}

inline void store_rgba(u8* out, Word rgba) noexcept {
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

inline constexpr ScanoutColors kUploaded{expand_uploaded_rgb};
inline constexpr ScanoutColors kShaded{expand_shaded_rgb};
inline constexpr ScanoutColors kDetail{expand_rgb555};

} // namespace detail

struct Surface::Impl {
    detail::TextureCache textures;
    bool bound{};

    [[nodiscard]] detail::Word display_rgba(usize index) const noexcept {
        const auto mode = display_mode_[index];
        if (mode == detail::kDisplayModeCustom) return detail::rgba_word(display_custom_[index]);
        return (mode == detail::kDisplayModeBitReplicated ? detail::kUploaded : detail::kShaded)[vram_[index]];
    }

    void render_rgb24(Region region, i32 line, u8* row) const noexcept;
    void render_detail(usize index, u8* out, usize stride) const noexcept;

    void clear_region(const Region& rect, u8 r, u8 g, u8 b);
    void upload_region(const Region& rect, const u8* pixels);
    void read_region(const Region& rect, u8* pixels) const;
    void move_region_fast(const Region& rect, i32 sx, i32 dst_x, i32 dst_y, i32 copy_width, i32 copy_height);
    void move_region_wrapped(const Region& rect, i32 dst_x, i32 dst_y, i32 copy_width, i32 copy_height);
    void move_region(const Region& rect, u32 x, u32 y);

    void sync_draw_state() noexcept;
    [[nodiscard]] detail::RasterState raster_state(i32 clut) noexcept;
    void plot_line_pixel(i32 x, i32 y, const detail::Attributes& attr, const detail::Paint& paint,
                         const detail::RasterState& raster) noexcept;
    void draw_solid_rectangle(const detail::SpanBounds& b, const detail::Attributes& attr, bool semi,
                              const detail::RasterState& raster);
    void draw_textured_rectangle(const detail::Vertex& origin, const detail::SpanBounds& b, const detail::Paint& paint,
                                 const detail::RasterState& raster);
    void draw_rectangle(detail::Vertex a, i32 w, i32 h, const detail::Paint& paint);
    void draw_triangle(detail::Vertex a, detail::Vertex b, detail::Vertex c, const detail::Paint& paint,
                       const detail::QuadBackdrop* backdrop = nullptr);
    void draw_line(const detail::Vertex& a, const detail::Vertex& b, const detail::Paint& paint);
    void draw_polyline(std::span<const detail::Vertex> points, const detail::Paint& paint);
    void draw_polygon(std::span<const detail::Vertex> corners, const detail::Paint& paint);

    void write_word(i32 x, i32 y, detail::Pixel value) noexcept {
        detail::Pixel& p = vram_[detail::word_offset(x, y)];
        if ((p & check_) == 0) {
            p = static_cast<detail::Pixel>(value | set_);
            if (auto* detail = textures.surface()) detail[detail::word_offset(x, y)].active = false;
        }
    }

    std::array<detail::Pixel, detail::kWidth * detail::kHeight> vram_{};
    std::array<u8, detail::kWidth * detail::kHeight> display_mode_{};
    std::array<detail::DisplayPixel, detail::kWidth * detail::kHeight> display_custom_{};
    detail::QuadBackdrop backdrop_;
    DrawState state{};
    i32 left_ = 0;
    i32 top_ = 0;
    i32 right_ = detail::kXMask;
    i32 bottom_ = detail::kYMask;
    i32 set_ = 0;
    i32 check_ = 0;
    i32 keep_u_ = detail::kColorMax;
    i32 keep_v_ = detail::kColorMax;
    i32 set_u_ = 0;
    i32 set_v_ = 0;
};

} // namespace bof3::video
