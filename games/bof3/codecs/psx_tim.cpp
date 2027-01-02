#include <bof3/assets/formats/texture.hpp>
#include <bof3/psx/tim.h>

#include "psx_internal.hpp"

#include <cstring>
#include <vector>

namespace {

constexpr core::u32 kTimMagic = 0x10u;
constexpr core::usize kTimFlagsOff = 4u;
constexpr core::usize kTimMinBytes = 8u;
constexpr core::u32 kRgbaStride = 4u;
constexpr core::u32 kShift5 = 5u;
constexpr core::u32 kShift10 = 10u;
constexpr core::u16 kMask5 = 0x1Fu;
constexpr core::u16 kStpBit = 0x8000u;
constexpr core::u8 kOpaqueAlpha = 0xFFu;
constexpr core::u8 kStpAlpha = 0x80u;
constexpr core::u32 kBitsPerByte = 8u;
constexpr core::u32 kExpandShiftLeft = 3u;
constexpr core::u32 kExpandShiftRight = 2u;
constexpr core::usize kAlphaIndex = 3u;
constexpr core::u32 kPixelsPerWord4Bpp = 4u;
constexpr core::u32 kBitsPerPixel4Bpp = 4u;
constexpr core::u32 kNibbleMask = 0x0Fu;
constexpr core::u32 kByteMask = 0xFFu;

[[nodiscard]] core::u8 Expand5To8(core::u16 c) noexcept {
    const core::u32 v = static_cast<core::u32>(c) & kMask5;
    return static_cast<core::u8>((v << kExpandShiftLeft) | (v >> kExpandShiftRight));
}

void WriteBgr555Rgba(core::u16 pixel, bool stp_alpha, core::u8* dst) noexcept {
    constexpr core::u32 kShifts[] = {0u, kShift5, kShift10};
    constexpr core::usize kRgbChannels = sizeof(kShifts) / sizeof(kShifts[0]);
    for (core::usize ch = 0u; ch < kRgbChannels; ++ch) {
        dst[ch] = Expand5To8(static_cast<core::u16>(static_cast<core::u32>(pixel) >> kShifts[ch]));
    }
    if (pixel == 0u) {
        dst[kAlphaIndex] = 0u;
        return;
    }
    dst[kAlphaIndex] = (stp_alpha && (pixel & kStpBit) != 0u) ? kStpAlpha : kOpaqueAlpha;
}

[[nodiscard]] core::u32 PixelWidth(const bof3::assets::formats::TimImage& tim) noexcept {
    switch (tim.mode) {
    case bof3::assets::formats::TimMode::Indexed4:
        return static_cast<core::u32>(tim.image.width) * kPixelsPerWord4Bpp;
    case bof3::assets::formats::TimMode::Indexed8:
        return static_cast<core::u32>(tim.image.width) * 2u;
    case bof3::assets::formats::TimMode::Direct15:
        return static_cast<core::u32>(tim.image.width);
    case bof3::assets::formats::TimMode::Direct24:
        return bof3::assets::formats::Direct24Width(tim.image);
    }
    return 0u;
}

[[nodiscard]] bool ValidateTimFlags(core::ByteSpan bytes) noexcept {
    if (bytes.size() < kTimMinBytes) return false;
    core::u32 magic = 0u;
    core::u32 flags = 0u;
    std::memcpy(&magic, bytes.data(), sizeof(magic));
    std::memcpy(&flags, bytes.data() + kTimFlagsOff, sizeof(flags));
    if (magic != kTimMagic) return false;
    const core::u32 pmd = flags & BOF3_TIM_SPEC_PMD_MASK;
    // Reject non-spec flags outside CF (0x08) and PMD (0x07), including erroneous 0x10 bit.
    if ((flags & ~(BOF3_TIM_SPEC_CF_BIT | BOF3_TIM_SPEC_PMD_MASK)) != 0u) return false;
    if (pmd > static_cast<core::u32>(BOF3_TIM_MODE_24BPP)) return false;
    const bool has_clut = (flags & BOF3_TIM_SPEC_CF_BIT) != 0u;
    return (pmd != static_cast<core::u32>(BOF3_TIM_MODE_4BPP) && pmd != static_cast<core::u32>(BOF3_TIM_MODE_8BPP)) ||
           has_clut;
}

[[nodiscard]] bof3_status_t DecodeIndexed(const bof3::assets::formats::TimImage& tim, core::u32 clut_row,
                                          bool stp_alpha, core::u8* out) noexcept {
    if (!tim.clut.has_value() || clut_row >= tim.clut->height) return BOF3_STATUS_NOT_FOUND;
    const auto& clut = *tim.clut;
    const core::u16* pal = clut.words.data() + static_cast<core::usize>(clut_row) * clut.width;
    const core::u32 width = PixelWidth(tim);
    const core::usize height = tim.image.height;
    const bool is_4bpp = tim.mode == bof3::assets::formats::TimMode::Indexed4;
    for (core::usize y = 0u; y < height; ++y) {
        const core::u16* row = tim.image.words.data() + y * tim.image.width;
        for (core::usize x = 0u; x < width; ++x) {
            core::u32 idx = 0u;
            if (is_4bpp) {
                idx = (static_cast<core::u32>(row[x / kPixelsPerWord4Bpp]) >>
                       ((x % kPixelsPerWord4Bpp) * kBitsPerPixel4Bpp)) &
                      kNibbleMask;
            } else {
                idx = (static_cast<core::u32>(row[x / 2u]) >> ((x % 2u) * kBitsPerByte)) & kByteMask;
            }
            if (idx >= clut.width) return BOF3_STATUS_CORRUPT_DATA;
            WriteBgr555Rgba(pal[idx], stp_alpha, out + (y * width + x) * kRgbaStride);
        }
    }
    return BOF3_STATUS_OK;
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_tim_inspect(bof3_bytes_view_t tim_bytes, bof3_tim_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(tim_bytes) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::ByteSpan raw = psx_codecs::ToByteSpan(tim_bytes);
    if (!ValidateTimFlags(raw)) return BOF3_STATUS_CORRUPT_DATA;
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto tim = bof3::assets::formats::DecodeTim(raw);
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
        out_info->mode = static_cast<bof3_tim_mode_t>(tim.mode);
        out_info->flags = tim.clut.has_value() ? BOF3_TIM_FLAG_HAS_CLUT : 0u;
        out_info->width = PixelWidth(tim);
        out_info->height = tim.image.height;
        out_info->pixel_x = tim.image.x;
        out_info->pixel_y = tim.image.y;
        if (tim.clut.has_value()) {
            out_info->clut_x = tim.clut->x;
            out_info->clut_y = tim.clut->y;
            out_info->clut_width = tim.clut->width;
            out_info->clut_height = tim.clut->height;
        }
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_tim_decode_rgba8(bof3_bytes_view_t tim_bytes, const bof3_tim_decode_options_t* options,
                                                  bof3_mut_bytes_view_t out_rgba8, core::usize* out_required) {
    if (out_required == nullptr || !psx_codecs::ValidView(tim_bytes) || !psx_codecs::ValidMutView(out_rgba8)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (options != nullptr && !psx_codecs::HeaderOk(&options->header, sizeof(*options))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::ByteSpan raw = psx_codecs::ToByteSpan(tim_bytes);
    if (!ValidateTimFlags(raw)) return BOF3_STATUS_CORRUPT_DATA;
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto tim = bof3::assets::formats::DecodeTim(raw);
        const core::u32 width = PixelWidth(tim);
        const core::usize needed = static_cast<core::usize>(width) * tim.image.height * kRgbaStride;
        *out_required = needed;
        if (out_rgba8.data == nullptr || out_rgba8.size < needed) return BOF3_STATUS_BUFFER_TOO_SMALL;
        const bool stp_alpha = options != nullptr && (options->flags & BOF3_TIM_DECODE_FLAG_STP_ALPHA) != 0u;
        const core::u32 clut_row = options != nullptr ? options->clut_row : 0u;

        if (tim.mode == bof3::assets::formats::TimMode::Direct24) {
            return bof3::assets::formats::DecodeDirect24Rgba(
                       tim.image, std::span<core::byte>{reinterpret_cast<core::byte*>(out_rgba8.data), needed})
                       ? BOF3_STATUS_OK
                       : BOF3_STATUS_CORRUPT_DATA;
        }
        if (tim.mode == bof3::assets::formats::TimMode::Direct15) {
            for (core::usize i = 0u; i < tim.image.words.size(); ++i) {
                WriteBgr555Rgba(tim.image.words[i], stp_alpha, out_rgba8.data + i * kRgbaStride);
            }
            return BOF3_STATUS_OK;
        }
        return DecodeIndexed(tim, clut_row, stp_alpha, out_rgba8.data);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_tim_encode(const bof3_tim_encode_options_t* options, bof3_bytes_view_t pixel_data,
                                            bof3_bytes_view_t clut_bgr555_data, bof3_mut_bytes_view_t out_tim,
                                            core::usize* out_required) {
    if (options == nullptr || out_required == nullptr || !psx_codecs::HeaderOk(&options->header, sizeof(*options)) ||
        !psx_codecs::ValidView(pixel_data) || !psx_codecs::ValidView(clut_bgr555_data) ||
        !psx_codecs::ValidMutView(out_tim)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (options->mode < BOF3_TIM_MODE_4BPP || options->mode > BOF3_TIM_MODE_24BPP) return BOF3_STATUS_UNSUPPORTED;
    if ((pixel_data.size % sizeof(core::u16)) != 0u || (clut_bgr555_data.size % sizeof(core::u16)) != 0u) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        std::vector<core::u16> img_words(pixel_data.size / sizeof(core::u16));
        if (!img_words.empty()) std::memcpy(img_words.data(), pixel_data.data, pixel_data.size);
        const core::u16 word_w =
            options->height == 0u ? core::u16{0u} : static_cast<core::u16>(img_words.size() / options->height);
        std::optional<bof3::assets::formats::WordGrid> clut;
        if (options->flags & BOF3_TIM_FLAG_HAS_CLUT) {
            std::vector<core::u16> pal_words(clut_bgr555_data.size / sizeof(core::u16));
            if (!pal_words.empty()) std::memcpy(pal_words.data(), clut_bgr555_data.data, clut_bgr555_data.size);
            const core::u16 clut_w = options->clut_colors;
            const core::u16 clut_h = clut_w == 0u ? core::u16{0u} : static_cast<core::u16>(pal_words.size() / clut_w);
            clut.emplace(bof3::assets::formats::WordGrid{
                options->clut_x,
                options->clut_y,
                clut_w,
                clut_h,
                std::move(pal_words),
            });
        }
        const bof3::assets::formats::TimImage tim{
            static_cast<bof3::assets::formats::TimMode>(options->mode),
            std::move(clut),
            {options->pixel_x, options->pixel_y, word_w, static_cast<core::u16>(options->height), std::move(img_words)},
            {},
            0u,
        };
        const auto encoded = bof3::assets::formats::EncodeTim(tim);
        return psx_codecs::CopySized(core::ByteSpan{encoded}, out_tim, out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_clut_decode_rgba8(bof3_bytes_view_t clut_bgr555, core::u32 flags,
                                                   bof3_mut_bytes_view_t out_rgba8, core::usize* out_required) {
    if (out_required == nullptr || !psx_codecs::ValidView(clut_bgr555) || !psx_codecs::ValidMutView(out_rgba8) ||
        (clut_bgr555.size % sizeof(core::u16)) != 0u) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::usize colors = clut_bgr555.size / sizeof(core::u16);
    const core::usize needed = colors * kRgbaStride;
    *out_required = needed;
    if (out_rgba8.data == nullptr || out_rgba8.size < needed) return BOF3_STATUS_BUFFER_TOO_SMALL;
    const bool stp_alpha = (flags & BOF3_TIM_DECODE_FLAG_STP_ALPHA) != 0u;
    for (core::usize i = 0u; i < colors; ++i) {
        core::u16 pixel = 0u;
        std::memcpy(&pixel, clut_bgr555.data + i * sizeof(core::u16), sizeof(pixel));
        WriteBgr555Rgba(pixel, stp_alpha, out_rgba8.data + i * kRgbaStride);
    }
    return BOF3_STATUS_OK;
}

} // extern "C"
