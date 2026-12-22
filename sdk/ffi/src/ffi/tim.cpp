#include <bof3/content/retail/texture.hpp>

#include "internal.hpp"

#include <cstring>
#include <limits>
#include <vector>

using namespace core;
using openbof::ffi_detail::as_const_bytes;
using openbof::ffi_detail::guard;

namespace {

u32 tim_pixel_width(bof3::retail::TimMode mode, u16 width_words) noexcept {
    switch (mode) {
    case bof3::retail::TimMode::indexed4:
        return static_cast<u32>(width_words) * 4U;
    case bof3::retail::TimMode::indexed8:
        return static_cast<u32>(width_words) * 2U;
    case bof3::retail::TimMode::direct15:
        return static_cast<u32>(width_words);
    case bof3::retail::TimMode::direct24:
        return (static_cast<u32>(width_words) * 2U) / 3U;
    }
    return 0U;
}

u8 expand_5_to_8(u16 ch5) noexcept {
    return static_cast<u8>((ch5 << 3U) | (ch5 >> 2U));
}

void write_psx_word_rgba(u16 word, u8* dst) noexcept {
    dst[0] = expand_5_to_8(word & 0x1FU);
    dst[1] = expand_5_to_8((word >> 5U) & 0x1FU);
    dst[2] = expand_5_to_8((word >> 10U) & 0x1FU);
    if (word == 0U) {
        dst[3] = u8{0x00};
    } else if ((word & 0x8000U) != 0U) {
        dst[3] = u8{0x80};
    } else {
        dst[3] = u8{0xFF};
    }
}

u8 word_byte(const std::vector<u16>& words, usize byte_index) noexcept {
    const u16 word = words[byte_index / 2U];
    return static_cast<u8>((byte_index % 2U == 0U) ? (word & 0xFFU) : (word >> 8U));
}

bool tim_is_indexed(bof3::retail::TimMode mode) noexcept {
    return mode == bof3::retail::TimMode::indexed4 || mode == bof3::retail::TimMode::indexed8;
}

openbof_status_t decode_tim_indexed(const bof3::retail::TimImage& tim, u32 clut_row, u32 bits, u8* out_rgba) noexcept {
    const auto& clut = *tim.clut;
    const usize row_base = static_cast<usize>(clut_row) * static_cast<usize>(clut.width);
    const u32 pixels_per_word = 16U / bits;
    const u16 mask = static_cast<u16>((1U << bits) - 1U);
    usize dst_offset = 0U;
    for (const u16 word : tim.image.words) {
        for (u32 lane = 0U; lane < pixels_per_word; ++lane) {
            const u16 idx = static_cast<u16>((word >> (lane * bits)) & mask);
            if (idx >= clut.width) {
                return OPENBOF_STATUS_INVALID_FORMAT;
            }
            write_psx_word_rgba(clut.words[row_base + idx], out_rgba + dst_offset);
            dst_offset += 4U;
        }
    }
    return OPENBOF_STATUS_OK;
}

void decode_tim_direct15(const bof3::retail::WordGrid& image, u8* out_rgba) noexcept {
    usize dst_offset = 0U;
    for (const u16 word : image.words) {
        write_psx_word_rgba(word, out_rgba + dst_offset);
        dst_offset += 4U;
    }
}

void decode_tim_direct24(const bof3::retail::WordGrid& image, usize pixel_count, u8* out_rgba) noexcept {
    for (usize i = 0U; i < pixel_count; ++i) {
        const usize src = i * 3U;
        u8* dst = out_rgba + i * 4U;
        dst[0] = word_byte(image.words, src);
        dst[1] = word_byte(image.words, src + 1U);
        dst[2] = word_byte(image.words, src + 2U);
        dst[3] = 0xFFU;
    }
}

openbof_status_t decode_tim_pixels(const bof3::retail::TimImage& tim, u32 clut_row, usize pixel_count,
                                   u8* out_rgba) noexcept {
    switch (tim.mode) {
    case bof3::retail::TimMode::indexed4:
        return decode_tim_indexed(tim, clut_row, 4U, out_rgba);
    case bof3::retail::TimMode::indexed8:
        return decode_tim_indexed(tim, clut_row, 8U, out_rgba);
    case bof3::retail::TimMode::direct15:
        decode_tim_direct15(tim.image, out_rgba);
        return OPENBOF_STATUS_OK;
    case bof3::retail::TimMode::direct24:
        decode_tim_direct24(tim.image, pixel_count, out_rgba);
        return OPENBOF_STATUS_OK;
    }
    return OPENBOF_STATUS_INVALID_FORMAT;
}

bool tim_dimensions_valid(const bof3::retail::TimImage& tim, u32& out_width, u32& out_height,
                          usize& out_pixels) noexcept {
    if (tim.mode == bof3::retail::TimMode::direct24 && (static_cast<u32>(tim.image.width) * 2U) % 3U != 0U) {
        return false;
    }
    const u32 width = tim_pixel_width(tim.mode, tim.image.width);
    const u32 height = static_cast<u32>(tim.image.height);
    if (width == 0U || height == 0U) {
        return false;
    }
    if (static_cast<usize>(width) > (std::numeric_limits<usize>::max() / 4U) / static_cast<usize>(height)) {
        return false;
    }
    out_width = width;
    out_height = height;
    out_pixels = static_cast<usize>(width) * static_cast<usize>(height);
    return true;
}

} // namespace

extern "C" {

openbof_status_t openbof_tim_inspect(const u8* bytes, usize len, openbof_tim_info_t* out_info) {
    if (!bytes || !out_info) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto tim = bof3::retail::decode_tim(as_const_bytes(bytes, len));
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->mode = static_cast<u32>(tim.mode);
        out_info->flags = tim.reserved_flags | (tim.clut ? 8U : 0U) | static_cast<u32>(tim.mode);
        if (tim.clut) {
            out_info->has_clut = 1U;
            out_info->clut_x = tim.clut->x;
            out_info->clut_y = tim.clut->y;
            out_info->clut_width_words = tim.clut->width;
            out_info->clut_height = tim.clut->height;
        }
        out_info->image_x = tim.image.x;
        out_info->image_y = tim.image.y;
        out_info->image_width_words = tim.image.width;
        out_info->image_height = tim.image.height;
        out_info->pixel_width = tim_pixel_width(tim.mode, tim.image.width);
        out_info->pixel_height = static_cast<u32>(tim.image.height);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_tim_decode_rgba8(const u8* bytes, usize len, u32 clut_row, u8* out_rgba, usize rgba_cap,
                                          u32* out_width, u32* out_height) {
    if (!bytes || !out_width || !out_height || (out_rgba == nullptr && rgba_cap != 0U)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto tim = bof3::retail::decode_tim(as_const_bytes(bytes, len));
        u32 width = 0U;
        u32 height = 0U;
        usize pixel_count = 0U;
        if (!tim_dimensions_valid(tim, width, height, pixel_count)) {
            return OPENBOF_STATUS_INVALID_FORMAT;
        }
        if (tim_is_indexed(tim.mode) && (!tim.clut || clut_row >= tim.clut->height)) {
            return OPENBOF_STATUS_OUT_OF_RANGE;
        }
        *out_width = width;
        *out_height = height;
        if (out_rgba == nullptr) {
            return OPENBOF_STATUS_OK;
        }
        if (rgba_cap < pixel_count * 4U) {
            return OPENBOF_STATUS_BUFFER_TOO_SMALL;
        }
        return decode_tim_pixels(tim, clut_row, pixel_count, out_rgba);
    });
}

} // extern "C"
