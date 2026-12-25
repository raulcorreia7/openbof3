#include <bof3/assets/formats/texture.hpp>

#include "ffi_internal.hpp"

#include <cstring>
#include <limits>
#include <vector>

using namespace core;
using openbof::detail::ffi::AsConstBytes;
using openbof::detail::ffi::Guard;

namespace {

constexpr u32 kTimClutFlag = 8U;
constexpr u32 kIndexed4Bits = 4U;
constexpr u32 kIndexed8Bits = 8U;
constexpr u32 kIndexed4PixelsPerWord = 4U;
constexpr u32 kDirect24BytesPerPixel = 3U;
constexpr usize kRgbaBytesPerPixel = 4U;
constexpr usize kAlphaChannelIndex = 3U;
constexpr u16 kRgb5Mask = 0x1FU;
constexpr u32 kRgb5GreenShift = 5U;
constexpr u32 kRgb5BlueShift = 10U;
constexpr u32 kRgb5ExpandLeftShift = 3U;
constexpr u16 kPsxSemiTransparentBit = 0x8000U;
constexpr u8 kAlphaTransparent = 0x00U;
constexpr u8 kAlphaSemiTransparent = 0x80U;
constexpr u8 kAlphaOpaque = 0xFFU;
constexpr u16 kLowByteMask = 0xFFU;
constexpr u32 kHighByteShift = 8U;

u32 TimPixelWidth(bof3::assets::formats::TimMode mode, u16 width_words) noexcept {
    switch (mode) {
    case bof3::assets::formats::TimMode::Indexed4:
        return static_cast<u32>(width_words) * kIndexed4PixelsPerWord;
    case bof3::assets::formats::TimMode::Indexed8:
        return static_cast<u32>(width_words) * 2U;
    case bof3::assets::formats::TimMode::Direct15:
        return static_cast<u32>(width_words);
    case bof3::assets::formats::TimMode::Direct24:
        return (static_cast<u32>(width_words) * 2U) / kDirect24BytesPerPixel;
    }
    return 0U;
}

u8 Expand5To8(u16 ch5) noexcept {
    return static_cast<u8>((ch5 << kRgb5ExpandLeftShift) | (ch5 >> 2U));
}

void WritePsxWordRgba(u16 word, u8* dst) noexcept {
    dst[0] = Expand5To8(word & kRgb5Mask);
    dst[1] = Expand5To8((word >> kRgb5GreenShift) & kRgb5Mask);
    dst[2] = Expand5To8((word >> kRgb5BlueShift) & kRgb5Mask);
    if (word == 0U) {
        dst[kAlphaChannelIndex] = kAlphaTransparent;
    } else if ((word & kPsxSemiTransparentBit) != 0U) {
        dst[kAlphaChannelIndex] = kAlphaSemiTransparent;
    } else {
        dst[kAlphaChannelIndex] = kAlphaOpaque;
    }
}

u8 WordByte(const std::vector<u16>& words, usize byte_index) noexcept {
    const u16 word = words[byte_index / 2U];
    return static_cast<u8>((byte_index % 2U == 0U) ? (word & kLowByteMask) : (word >> kHighByteShift));
}

bool TimIsIndexed(bof3::assets::formats::TimMode mode) noexcept {
    return mode == bof3::assets::formats::TimMode::Indexed4 || mode == bof3::assets::formats::TimMode::Indexed8;
}

openbof_status_t DecodeTimIndexed(const bof3::assets::formats::TimImage& tim, u32 clut_row, u32 bits,
                                  u8* out_rgba) noexcept {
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
            WritePsxWordRgba(clut.words[row_base + idx], out_rgba + dst_offset);
            dst_offset += kRgbaBytesPerPixel;
        }
    }
    return OPENBOF_STATUS_OK;
}

void DecodeTimDirect15(const bof3::assets::formats::WordGrid& image, u8* out_rgba) noexcept {
    usize dst_offset = 0U;
    for (const u16 word : image.words) {
        WritePsxWordRgba(word, out_rgba + dst_offset);
        dst_offset += kRgbaBytesPerPixel;
    }
}

void DecodeTimDirect24(const bof3::assets::formats::WordGrid& image, usize pixel_count, u8* out_rgba) noexcept {
    for (usize i = 0U; i < pixel_count; ++i) {
        const usize src = i * kDirect24BytesPerPixel;
        u8* dst = out_rgba + i * kRgbaBytesPerPixel;
        dst[0] = WordByte(image.words, src);
        dst[1] = WordByte(image.words, src + 1U);
        dst[2] = WordByte(image.words, src + 2U);
        dst[kAlphaChannelIndex] = kAlphaOpaque;
    }
}

openbof_status_t DecodeTimPixels(const bof3::assets::formats::TimImage& tim, u32 clut_row, usize pixel_count,
                                 u8* out_rgba) noexcept {
    switch (tim.mode) {
    case bof3::assets::formats::TimMode::Indexed4:
        return DecodeTimIndexed(tim, clut_row, kIndexed4Bits, out_rgba);
    case bof3::assets::formats::TimMode::Indexed8:
        return DecodeTimIndexed(tim, clut_row, kIndexed8Bits, out_rgba);
    case bof3::assets::formats::TimMode::Direct15:
        DecodeTimDirect15(tim.image, out_rgba);
        return OPENBOF_STATUS_OK;
    case bof3::assets::formats::TimMode::Direct24:
        DecodeTimDirect24(tim.image, pixel_count, out_rgba);
        return OPENBOF_STATUS_OK;
    }
    return OPENBOF_STATUS_INVALID_FORMAT;
}

bool TimDimensionsValid(const bof3::assets::formats::TimImage& tim, u32& out_width, u32& out_height,
                        usize& out_pixels) noexcept {
    if (tim.mode == bof3::assets::formats::TimMode::Direct24 &&
        (static_cast<u32>(tim.image.width) * 2U) % kDirect24BytesPerPixel != 0U) {
        return false;
    }
    const u32 width = TimPixelWidth(tim.mode, tim.image.width);
    const u32 height = static_cast<u32>(tim.image.height);
    if (width == 0U || height == 0U) {
        return false;
    }
    if (static_cast<usize>(width) >
        (std::numeric_limits<usize>::max() / kRgbaBytesPerPixel) / static_cast<usize>(height)) {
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
    return Guard([&] {
        const auto tim = bof3::assets::formats::DecodeTim(AsConstBytes(bytes, len));
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->mode = static_cast<u32>(tim.mode);
        out_info->flags = tim.reserved_flags | (tim.clut ? kTimClutFlag : 0U) | static_cast<u32>(tim.mode);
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
        out_info->pixel_width = TimPixelWidth(tim.mode, tim.image.width);
        out_info->pixel_height = static_cast<u32>(tim.image.height);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_tim_decode_rgba8(const u8* bytes, usize len, u32 clut_row, u8* out_rgba, usize rgba_cap,
                                          u32* out_width, u32* out_height) {
    if (!bytes || !out_width || !out_height || (out_rgba == nullptr && rgba_cap != 0U)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const auto tim = bof3::assets::formats::DecodeTim(AsConstBytes(bytes, len));
        u32 width = 0U;
        u32 height = 0U;
        usize pixel_count = 0U;
        if (!TimDimensionsValid(tim, width, height, pixel_count)) {
            return OPENBOF_STATUS_INVALID_FORMAT;
        }
        if (TimIsIndexed(tim.mode) && (!tim.clut || clut_row >= tim.clut->height)) {
            return OPENBOF_STATUS_OUT_OF_RANGE;
        }
        *out_width = width;
        *out_height = height;
        if (out_rgba == nullptr) {
            return OPENBOF_STATUS_OK;
        }
        if (rgba_cap < pixel_count * kRgbaBytesPerPixel) {
            return OPENBOF_STATUS_BUFFER_TOO_SMALL;
        }
        return DecodeTimPixels(tim, clut_row, pixel_count, out_rgba);
    });
}

} // extern "C"
