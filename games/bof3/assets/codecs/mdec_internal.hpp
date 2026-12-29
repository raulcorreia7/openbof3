#pragma once

// Internal MDEC interfaces: 8x8 separable IDCT, YCbCr subblock converters, and VLC block decoder.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <expected>
#include <optional>
#include <string_view>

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

inline constexpr std::array<core::u8, kBlockSize> kZigZag = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

inline constexpr std::array<core::u8, kBlockSize> kQuantTable = {
    2,  16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34,
    34, 38, 22, 22, 26, 27, 29, 34, 37, 40, 22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32,
    35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83,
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

class BitReader {
public:
    static constexpr core::u32 kWordBits = 16u;
    static constexpr core::u32 kWordPairBits = 32u;
    static constexpr core::u32 kRefillThresholdBits = 48u;
    static constexpr core::u32 kBitBufBits = 64u;
    static constexpr core::usize kWordPairBytes = 4u;

    explicit BitReader(core::ByteSpan data) noexcept
        : m_ptr(data.data()), m_end(data.data() + (data.size() & ~core::usize{1u})) {}

    void Refill() noexcept;

    [[nodiscard]] bool Ensure(core::u32 n) noexcept {
        if (m_bits_left < n) Refill();
        return m_bits_left >= n;
    }

    [[nodiscard]] core::u32 PeekUnchecked(core::u32 n) const noexcept {
        return (n == 0u || n > kBitBufBits) ? 0u : static_cast<core::u32>(m_buf >> (kBitBufBits - n));
    }

    void Consume(core::u32 n) noexcept {
        m_buf <<= n;
        m_bits_left -= n;
    }

    [[nodiscard]] std::optional<core::u32> Peek(core::u32 n) noexcept {
        if (!Ensure(n)) return std::nullopt;
        return PeekUnchecked(n);
    }

    [[nodiscard]] std::optional<core::u32> Read(core::u32 n) noexcept {
        if (!Ensure(n)) return std::nullopt;
        const core::u32 value = PeekUnchecked(n);
        Consume(n);
        return value;
    }

private:
    const core::byte* m_ptr = nullptr;
    const core::byte* m_end = nullptr;
    core::u64 m_buf = 0u;
    core::u32 m_bits_left = 0u;
};

// Returns true when the block is DC-only (pixel value written to dc_pixel, output untouched).
template <bool kQScaleZero, bool kVersion3>
[[nodiscard]] std::expected<bool, std::string_view> DecodeBlock(BitReader& bits, const core::i32* scaled_quant_zz,
                                                                bool luma, core::i32& dc_predictor, core::i16& dc_pixel,
                                                                Block& output) noexcept;

extern template std::expected<bool, std::string_view>
DecodeBlock<false, false>(BitReader&, const core::i32*, bool, core::i32&, core::i16&, Block&) noexcept;
extern template std::expected<bool, std::string_view> DecodeBlock<false, true>(BitReader&, const core::i32*, bool,
                                                                               core::i32&, core::i16&, Block&) noexcept;
extern template std::expected<bool, std::string_view> DecodeBlock<true, false>(BitReader&, const core::i32*, bool,
                                                                               core::i32&, core::i16&, Block&) noexcept;
extern template std::expected<bool, std::string_view> DecodeBlock<true, true>(BitReader&, const core::i32*, bool,
                                                                              core::i32&, core::i16&, Block&) noexcept;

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
