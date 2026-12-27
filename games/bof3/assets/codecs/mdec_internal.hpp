#pragma once

// Internal MDEC 8x8 separable IDCT interface (scalar reference + runtime SIMD dispatch).

#include <engine/core/scalars.hpp>

#include <algorithm>
#include <array>

namespace bof3::assets::codecs::mdec::detail {

inline constexpr core::usize kBlockDim = 8u;
inline constexpr core::usize kBlockSize = kBlockDim * kBlockDim;
inline constexpr core::i32 kIdctVerticalShift = 3;
inline constexpr core::i32 kIdctHorizontalShift = 4;
inline constexpr core::i32 kIdctProductShift = 7;
inline constexpr core::i32 kIdctVerticalOutShift = 4;
inline constexpr core::i32 kIdctVerticalBits = 13;
inline constexpr core::i32 kIdctHorizontalBits = 17;
inline constexpr core::i32 kIdctBias = 128;
inline constexpr core::i32 kIdctOutShift = 8;
inline constexpr core::i32 kSignedByteMin = -128;
inline constexpr core::i32 kSignedByteMax = 127;

using Block = std::array<core::i16, kBlockSize>;

// Q15 cosine basis, floor(32768 * cos((2x+1)u*pi/16)), with DC scaled by 1/sqrt(2).
inline constexpr std::array<core::i16, kBlockSize> kBasis = {
    23170,  23170,  23170,  23170, 23170, 23170,  23170,  23170,  32138,  27245,  18204,  6392,   -6393,
    -18205, -27246, -32139, 30273, 12539, -12540, -30274, -30274, -12540, 12539,  30273,  27245,  -6393,
    -32139, -18205, 18204,  32138, 6392,  -27246, 23170,  -23171, -23171, 23170,  23170,  -23171, -23171,
    23170,  18204,  -32139, 6392,  27245, -27246, -6393,  32138,  -18205, 12539,  -30274, 30273,  -12540,
    -12540, 30273,  -30274, 12539, 6392,  -18205, 27245,  -32139, 32138,  -27246, 18204,  -6393,
};

template <core::i32 kShift> consteval std::array<core::i32, kBlockSize> BuildShiftedBasis() {
    std::array<core::i32, kBlockSize> out{};
    for (core::usize i = 0u; i < kBlockSize; ++i) out[i] = core::i32{kBasis[i]} >> kShift;
    return out;
}

alignas(32) inline constexpr auto kVertBasis = BuildShiftedBasis<kIdctVerticalShift>();
alignas(32) inline constexpr auto kHorizBasis = BuildShiftedBasis<kIdctHorizontalShift>();

[[nodiscard]] inline core::i32 WrapSigned(core::i32 value, core::i32 bits) noexcept {
    const core::i32 sign = 1 << (bits - 1);
    return ((value + sign) & (2 * sign - 1)) - sign;
}

[[nodiscard]] inline core::i16 ClampIdctPixel(core::i32 sum) noexcept {
    return static_cast<core::i16>(std::clamp((WrapSigned(sum, kIdctHorizontalBits) + kIdctBias) >> kIdctOutShift,
                                             kSignedByteMin, kSignedByteMax));
}

void Idct2dScalar(const Block& coeff, core::u8 nonzero_cols, core::u64 col_rows, Block& output) noexcept;
void Idct2d(const Block& coeff, core::u8 nonzero_cols, core::u64 col_rows, Block& output) noexcept;

// Runtime-dispatched 0-LSB bit-exact 8x8 YCbCr -> RGBA8 / RGB24 subblock converters.
void ConvertYcbcrSubblockRgba8Scalar(core::byte* base, core::usize row_stride, const Block& cr, const Block& cb,
                                     bool cr_dc, bool cb_dc, core::i16 cr_val, core::i16 cb_val,
                                     core::usize chroma_offset, const Block& y_blk) noexcept;
void ConvertYcbcrSubblockRgba8Simd(core::byte* base, core::usize row_stride, const Block& cr, const Block& cb,
                                   bool cr_dc, bool cb_dc, core::i16 cr_val, core::i16 cb_val,
                                   core::usize chroma_offset, const Block& y_blk) noexcept;

void ConvertYcbcrSubblockRgb24Scalar(core::byte* base, core::usize row_stride, const Block& cr, const Block& cb,
                                     bool cr_dc, bool cb_dc, core::i16 cr_val, core::i16 cb_val,
                                     core::usize chroma_offset, const Block& y_blk) noexcept;
void ConvertYcbcrSubblockRgb24Simd(core::byte* base, core::usize row_stride, const Block& cr, const Block& cb,
                                   bool cr_dc, bool cb_dc, core::i16 cr_val, core::i16 cb_val,
                                   core::usize chroma_offset, const Block& y_blk) noexcept;

} // namespace bof3::assets::codecs::mdec::detail
