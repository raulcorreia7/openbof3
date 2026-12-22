// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#include "surface_impl.hpp"

namespace bof3::video {
using namespace detail;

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

void Surface::Impl::move_region_fast(const Region& rect, i32 sx, i32 dst_x, i32 dst_y, i32 copy_width,
                                     i32 copy_height) {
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
            std::memmove(detail + dst_offset, detail + src_offset,
                         static_cast<usize>(copy_width) * sizeof(DetailBlock));
    }
}

void Surface::Impl::move_region_wrapped(const Region& rect, i32 dst_x, i32 dst_y, i32 copy_width, i32 copy_height) {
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
        move_region_fast(rect, sx, dst_x, dst_y, copy_width, copy_height);
        return;
    }
    move_region_wrapped(rect, dst_x, dst_y, copy_width, copy_height);
}

} // namespace bof3::video
