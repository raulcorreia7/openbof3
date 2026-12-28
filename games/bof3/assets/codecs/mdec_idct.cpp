#include <engine/core/hardware_caps.hpp>

#include "mdec_internal.hpp"

#include <bit>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define BOF3_MDEC_X86_ATTR 1
#else
  #define BOF3_MDEC_X86_ATTR 0
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <immintrin.h>
  #define BOF3_MDEC_MSVC_X86 1
#else
  #define BOF3_MDEC_MSVC_X86 0
#endif

#if defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define BOF3_MDEC_HAS_NEON 1
#else
  #define BOF3_MDEC_HAS_NEON 0
#endif

#if defined(__wasm_simd128__)
  #include <wasm_simd128.h>
  #define BOF3_MDEC_HAS_WASM 1
#else
  #define BOF3_MDEC_HAS_WASM 0
#endif

namespace bof3::assets::codecs::mdec::detail {
namespace {

using core::i16;
using core::i32;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

constexpr u32 kRowBitMask = 0xFFu;
#if BOF3_MDEC_HAS_NEON || BOF3_MDEC_HAS_WASM
constexpr usize kSimdAlign16 = 16u;
#endif

void Idct2dSingleColScalar(const Block& coeff, u32 rows, Block& output) noexcept {
    std::array<i32, kBlockDim> vert{};
    while (rows != 0u) {
        const auto freq = static_cast<usize>(std::countr_zero(rows));
        rows &= rows - 1u;
        const i32 v = coeff[freq * kBlockDim];
        const i32* v_row = kVertBasis.data() + freq * kBlockDim;
        for (usize y = 0u; y < kBlockDim; ++y) vert[y] += (v * v_row[y]) >> kIdctProductShift;
    }
    constexpr i32 kHScale = kHorizBasis[0];
    for (usize y = 0u; y < kBlockDim; ++y) {
        const i32 v = WrapSigned(vert[y] >> kIdctVerticalOutShift, kIdctVerticalBits);
        const i16 px = ClampIdctPixel((v * kHScale) >> kIdctProductShift);
        const usize base = y * kBlockDim;
        for (usize x = 0u; x < kBlockDim; ++x) output[base + x] = px;
    }
}

void AccumulateColumnScalar(const Block& coeff, usize col, u32 rows,
                            std::array<std::array<i32, kBlockDim>, kBlockDim>& sums) noexcept {
    const i32* h_row = kHorizBasis.data() + col * kBlockDim;
    if (rows == 1u) {
        const i32 v_dc = WrapSigned(((i32{coeff[col]} * kVertBasis[0]) >> kIdctProductShift) >> kIdctVerticalOutShift,
                                    kIdctVerticalBits);
        std::array<i32, kBlockDim> h_line{};
        for (usize x = 0u; x < kBlockDim; ++x) h_line[x] = (v_dc * h_row[x]) >> kIdctProductShift;
        for (usize y = 0u; y < kBlockDim; ++y) {
            for (usize x = 0u; x < kBlockDim; ++x) sums[y][x] += h_line[x];
        }
        return;
    }
    std::array<i32, kBlockDim> vert{};
    while (rows != 0u) {
        const auto freq = static_cast<usize>(std::countr_zero(rows));
        rows &= rows - 1u;
        const i32 v = coeff[freq * kBlockDim + col];
        const i32* v_row = kVertBasis.data() + freq * kBlockDim;
        for (usize y = 0u; y < kBlockDim; ++y) vert[y] += (v * v_row[y]) >> kIdctProductShift;
    }
    for (usize y = 0u; y < kBlockDim; ++y) {
        const i32 v = WrapSigned(vert[y] >> kIdctVerticalOutShift, kIdctVerticalBits);
        for (usize x = 0u; x < kBlockDim; ++x) sums[y][x] += (v * h_row[x]) >> kIdctProductShift;
    }
}

#if BOF3_MDEC_X86_ATTR || BOF3_MDEC_MSVC_X86

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("sse2")))
  #endif
__m128i MulI16PairToI32Sse2(__m128i a_i16, __m128i b_i16) noexcept {
    const __m128i lo = _mm_mullo_epi16(a_i16, b_i16);
    const __m128i hi = _mm_mulhi_epi16(a_i16, b_i16);
    return _mm_unpacklo_epi16(lo, hi);
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("sse2")))
  #endif
__m128i WrapSignedSse2(__m128i val, i32 bits) noexcept {
    const __m128i sign = _mm_set1_epi32(1 << (bits - 1));
    const __m128i mask = _mm_set1_epi32((1 << bits) - 1);
    return _mm_sub_epi32(_mm_and_si128(_mm_add_epi32(val, sign), mask), sign);
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("sse2")))
  #endif
__m128i ClampAndPackRowSse2(__m128i lo, __m128i hi) noexcept {
    const __m128i bias = _mm_set1_epi32(kIdctBias);
    const __m128i lo_s = _mm_srai_epi32(_mm_add_epi32(WrapSignedSse2(lo, kIdctHorizontalBits), bias), kIdctOutShift);
    const __m128i hi_s = _mm_srai_epi32(_mm_add_epi32(WrapSignedSse2(hi, kIdctHorizontalBits), bias), kIdctOutShift);
    const __m128i packed = _mm_packs_epi32(lo_s, hi_s);
    return _mm_min_epi16(_mm_max_epi16(packed, _mm_set1_epi16(kSignedByteMin)), _mm_set1_epi16(kSignedByteMax));
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("sse2"), always_inline)) inline
  #endif
    void AccumRowSse2(__m128i vy, __m128i h_i16, __m128i h_hi16, __m128i& sum_lo, __m128i& sum_hi) noexcept {
    sum_lo = _mm_add_epi32(sum_lo, _mm_srai_epi32(MulI16PairToI32Sse2(vy, h_i16), kIdctProductShift));
    sum_hi = _mm_add_epi32(sum_hi, _mm_srai_epi32(MulI16PairToI32Sse2(vy, h_hi16), kIdctProductShift));
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("sse2")))
  #endif
void Idct2dSse2(const Block& coeff, u8 nonzero_cols, u64 col_rows, Block& output) noexcept {
    if (nonzero_cols == 1u) {
        Idct2dSingleColScalar(coeff, static_cast<u32>(col_rows & kRowBitMask), output);
        return;
    }
    __m128i sums_lo[kBlockDim];
    __m128i sums_hi[kBlockDim];
    for (usize y = 0u; y < kBlockDim; ++y) {
        sums_lo[y] = _mm_setzero_si128();
        sums_hi[y] = _mm_setzero_si128();
    }
    u32 cols = nonzero_cols;
    while (cols != 0u) {
        const auto col = static_cast<usize>(std::countr_zero(cols));
        cols &= cols - 1u;
        const i32* h_row = kHorizBasis.data() + col * kBlockDim;
        const __m128i h_i16 = _mm_packs_epi32(_mm_load_si128(reinterpret_cast<const __m128i*>(h_row)),
                                              _mm_load_si128(reinterpret_cast<const __m128i*>(h_row + 4u)));
        const __m128i h_hi16 = _mm_unpackhi_epi64(h_i16, h_i16);
        u32 rows = static_cast<u32>((col_rows >> (col * kBlockDim)) & kRowBitMask);
        __m128i v_lo = _mm_setzero_si128();
        __m128i v_hi = _mm_setzero_si128();
        while (rows != 0u) {
            const auto freq = static_cast<usize>(std::countr_zero(rows));
            rows &= rows - 1u;
            const __m128i v = _mm_set1_epi16(coeff[freq * kBlockDim + col]);
            const i32* v_row = kVertBasis.data() + freq * kBlockDim;
            const __m128i b_i16 = _mm_packs_epi32(_mm_load_si128(reinterpret_cast<const __m128i*>(v_row)),
                                                  _mm_load_si128(reinterpret_cast<const __m128i*>(v_row + 4u)));
            v_lo = _mm_add_epi32(v_lo, _mm_srai_epi32(MulI16PairToI32Sse2(v, b_i16), kIdctProductShift));
            v_hi = _mm_add_epi32(
                v_hi, _mm_srai_epi32(MulI16PairToI32Sse2(v, _mm_unpackhi_epi64(b_i16, b_i16)), kIdctProductShift));
        }
        // Register-only 16-bit lane broadcasts (zero stack STLF stall).
        const __m128i w_lo = WrapSignedSse2(_mm_srai_epi32(v_lo, kIdctVerticalOutShift), kIdctVerticalBits);
        const __m128i w_hi = WrapSignedSse2(_mm_srai_epi32(v_hi, kIdctVerticalOutShift), kIdctVerticalBits);
        const __m128i w16 = _mm_packs_epi32(w_lo, w_hi);
        const __m128i w16_hi = _mm_unpackhi_epi64(w16, w16);
        constexpr usize kRow3 = 3u;
        constexpr usize kRow4 = 4u;
        constexpr usize kRow5 = 5u;
        constexpr usize kRow6 = 6u;
        constexpr usize kRow7 = 7u;
        AccumRowSse2(_mm_shufflelo_epi16(w16, _MM_SHUFFLE(0, 0, 0, 0)), h_i16, h_hi16, sums_lo[0], sums_hi[0]);
        AccumRowSse2(_mm_shufflelo_epi16(w16, _MM_SHUFFLE(1, 1, 1, 1)), h_i16, h_hi16, sums_lo[1], sums_hi[1]);
        AccumRowSse2(_mm_shufflelo_epi16(w16, _MM_SHUFFLE(2, 2, 2, 2)), h_i16, h_hi16, sums_lo[2], sums_hi[2]);
        AccumRowSse2(_mm_shufflelo_epi16(w16, _MM_SHUFFLE(3, 3, 3, 3)), h_i16, h_hi16, sums_lo[kRow3], sums_hi[kRow3]);
        AccumRowSse2(_mm_shufflelo_epi16(w16_hi, _MM_SHUFFLE(0, 0, 0, 0)), h_i16, h_hi16, sums_lo[kRow4],
                     sums_hi[kRow4]);
        AccumRowSse2(_mm_shufflelo_epi16(w16_hi, _MM_SHUFFLE(1, 1, 1, 1)), h_i16, h_hi16, sums_lo[kRow5],
                     sums_hi[kRow5]);
        AccumRowSse2(_mm_shufflelo_epi16(w16_hi, _MM_SHUFFLE(2, 2, 2, 2)), h_i16, h_hi16, sums_lo[kRow6],
                     sums_hi[kRow6]);
        AccumRowSse2(_mm_shufflelo_epi16(w16_hi, _MM_SHUFFLE(3, 3, 3, 3)), h_i16, h_hi16, sums_lo[kRow7],
                     sums_hi[kRow7]);
    }
    for (usize y = 0u; y < kBlockDim; ++y) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output.data() + y * kBlockDim),
                         ClampAndPackRowSse2(sums_lo[y], sums_hi[y]));
    }
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("avx2")))
  #endif
__m256i WrapSignedAvx2(__m256i val, i32 bits) noexcept {
    const __m256i sign = _mm256_set1_epi32(1 << (bits - 1));
    const __m256i mask = _mm256_set1_epi32((1 << bits) - 1);
    return _mm256_sub_epi32(_mm256_and_si256(_mm256_add_epi32(val, sign), mask), sign);
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("avx2")))
  #endif
__m128i ClampAndPackRowAvx2(__m256i sum) noexcept {
    const __m256i wrapped = WrapSignedAvx2(sum, kIdctHorizontalBits);
    const __m256i shifted = _mm256_srai_epi32(_mm256_add_epi32(wrapped, _mm256_set1_epi32(kIdctBias)), kIdctOutShift);
    const __m256i clamped = _mm256_min_epi32(_mm256_max_epi32(shifted, _mm256_set1_epi32(kSignedByteMin)),
                                             _mm256_set1_epi32(kSignedByteMax));
    const __m256i packed = _mm256_packs_epi32(clamped, clamped);
    const __m256i ordered = _mm256_permute4x64_epi64(packed, 0xD8);
    return _mm256_castsi256_si128(ordered);
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("avx2"), always_inline)) inline
  #endif
    void StoreBroadcastI16RowAvx2(i16* dst, __m128i v_dup_lo) noexcept {
    _mm_storeu_si128(reinterpret_cast<__m128i*>(dst), _mm_unpacklo_epi64(v_dup_lo, v_dup_lo));
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("avx2")))
  #endif
void Idct2dSingleColAvx2(const Block& coeff, u32 rows, Block& output) noexcept {
    __m256i vert = _mm256_setzero_si256();
    while (rows != 0u) {
        const auto freq = static_cast<usize>(std::countr_zero(rows));
        rows &= rows - 1u;
        const __m256i v = _mm256_set1_epi32(i32{coeff[freq * kBlockDim]});
        const __m256i basis = _mm256_load_si256(reinterpret_cast<const __m256i*>(kVertBasis.data() + freq * kBlockDim));
        vert = _mm256_add_epi32(vert, _mm256_srai_epi32(_mm256_mullo_epi32(v, basis), kIdctProductShift));
    }
    const __m256i wrapped = WrapSignedAvx2(_mm256_srai_epi32(vert, kIdctVerticalOutShift), kIdctVerticalBits);
    const __m256i h_prod =
        _mm256_srai_epi32(_mm256_mullo_epi32(wrapped, _mm256_set1_epi32(kHorizBasis[0])), kIdctProductShift);
    // Register-only 16-bit lane broadcasts (zero col_px stack STLF stall).
    const __m128i px_lo = ClampAndPackRowAvx2(h_prod);
    const __m128i px_hi = _mm_unpackhi_epi64(px_lo, px_lo);
    constexpr usize kRow3 = 3u;
    constexpr usize kRow4 = 4u;
    constexpr usize kRow5 = 5u;
    constexpr usize kRow6 = 6u;
    constexpr usize kRow7 = 7u;
    StoreBroadcastI16RowAvx2(output.data() + 0u * kBlockDim, _mm_shufflelo_epi16(px_lo, _MM_SHUFFLE(0, 0, 0, 0)));
    StoreBroadcastI16RowAvx2(output.data() + 1u * kBlockDim, _mm_shufflelo_epi16(px_lo, _MM_SHUFFLE(1, 1, 1, 1)));
    StoreBroadcastI16RowAvx2(output.data() + 2u * kBlockDim, _mm_shufflelo_epi16(px_lo, _MM_SHUFFLE(2, 2, 2, 2)));
    StoreBroadcastI16RowAvx2(output.data() + kRow3 * kBlockDim, _mm_shufflelo_epi16(px_lo, _MM_SHUFFLE(3, 3, 3, 3)));
    StoreBroadcastI16RowAvx2(output.data() + kRow4 * kBlockDim, _mm_shufflelo_epi16(px_hi, _MM_SHUFFLE(0, 0, 0, 0)));
    StoreBroadcastI16RowAvx2(output.data() + kRow5 * kBlockDim, _mm_shufflelo_epi16(px_hi, _MM_SHUFFLE(1, 1, 1, 1)));
    StoreBroadcastI16RowAvx2(output.data() + kRow6 * kBlockDim, _mm_shufflelo_epi16(px_hi, _MM_SHUFFLE(2, 2, 2, 2)));
    StoreBroadcastI16RowAvx2(output.data() + kRow7 * kBlockDim, _mm_shufflelo_epi16(px_hi, _MM_SHUFFLE(3, 3, 3, 3)));
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("avx2"), always_inline)) inline
  #endif
    void AccumRowAvx2(__m256i& sum, __m256i vy, __m256i h_vec) noexcept {
    sum = _mm256_add_epi32(sum, _mm256_srai_epi32(_mm256_mullo_epi32(vy, h_vec), kIdctProductShift));
}

  #if BOF3_MDEC_X86_ATTR
__attribute__((target("avx2")))
  #endif
void Idct2dAvx2(const Block& coeff, u8 nonzero_cols, u64 col_rows, Block& output) noexcept {
    if (nonzero_cols == 1u) {
        Idct2dSingleColAvx2(coeff, static_cast<u32>(col_rows & kRowBitMask), output);
        return;
    }

    __m256i sums[kBlockDim];
    for (__m256i& sum : sums) sum = _mm256_setzero_si256();

    u32 cols = nonzero_cols;
    while (cols != 0u) {
        const auto col = static_cast<usize>(std::countr_zero(cols));
        cols &= cols - 1u;
        const __m256i h_vec = _mm256_load_si256(reinterpret_cast<const __m256i*>(kHorizBasis.data() + col * kBlockDim));
        u32 rows = static_cast<u32>((col_rows >> (col * kBlockDim)) & kRowBitMask);
        if (rows == 1u) {
            const i32 v_dc = WrapSigned(
                ((i32{coeff[col]} * kVertBasis[0]) >> kIdctProductShift) >> kIdctVerticalOutShift, kIdctVerticalBits);
            const __m256i h_line =
                _mm256_srai_epi32(_mm256_mullo_epi32(_mm256_set1_epi32(v_dc), h_vec), kIdctProductShift);
            for (__m256i& sum : sums) sum = _mm256_add_epi32(sum, h_line);
            continue;
        }
        __m256i vert = _mm256_setzero_si256();
        while (rows != 0u) {
            const auto freq = static_cast<usize>(std::countr_zero(rows));
            rows &= rows - 1u;
            const __m256i v = _mm256_set1_epi32(i32{coeff[freq * kBlockDim + col]});
            const __m256i basis =
                _mm256_load_si256(reinterpret_cast<const __m256i*>(kVertBasis.data() + freq * kBlockDim));
            vert = _mm256_add_epi32(vert, _mm256_srai_epi32(_mm256_mullo_epi32(v, basis), kIdctProductShift));
        }
        // Register-only lane broadcasts via permute2x128 + shuffle_epi32 (zero stack STLF stall).
        const __m256i wrapped = WrapSignedAvx2(_mm256_srai_epi32(vert, kIdctVerticalOutShift), kIdctVerticalBits);
        const __m256i w_lo = _mm256_permute2x128_si256(wrapped, wrapped, 0x00);
        const __m256i w_hi = _mm256_permute2x128_si256(wrapped, wrapped, 0x11);
        constexpr usize kRow3 = 3u;
        constexpr usize kRow4 = 4u;
        constexpr usize kRow5 = 5u;
        constexpr usize kRow6 = 6u;
        constexpr usize kRow7 = 7u;
        AccumRowAvx2(sums[0], _mm256_shuffle_epi32(w_lo, _MM_SHUFFLE(0, 0, 0, 0)), h_vec);
        AccumRowAvx2(sums[1], _mm256_shuffle_epi32(w_lo, _MM_SHUFFLE(1, 1, 1, 1)), h_vec);
        AccumRowAvx2(sums[2], _mm256_shuffle_epi32(w_lo, _MM_SHUFFLE(2, 2, 2, 2)), h_vec);
        AccumRowAvx2(sums[kRow3], _mm256_shuffle_epi32(w_lo, _MM_SHUFFLE(3, 3, 3, 3)), h_vec);
        AccumRowAvx2(sums[kRow4], _mm256_shuffle_epi32(w_hi, _MM_SHUFFLE(0, 0, 0, 0)), h_vec);
        AccumRowAvx2(sums[kRow5], _mm256_shuffle_epi32(w_hi, _MM_SHUFFLE(1, 1, 1, 1)), h_vec);
        AccumRowAvx2(sums[kRow6], _mm256_shuffle_epi32(w_hi, _MM_SHUFFLE(2, 2, 2, 2)), h_vec);
        AccumRowAvx2(sums[kRow7], _mm256_shuffle_epi32(w_hi, _MM_SHUFFLE(3, 3, 3, 3)), h_vec);
    }

    for (usize y = 0u; y < kBlockDim; ++y) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output.data() + y * kBlockDim), ClampAndPackRowAvx2(sums[y]));
    }
}

#endif // BOF3_MDEC_X86_ATTR || BOF3_MDEC_MSVC_X86

#if BOF3_MDEC_HAS_NEON

int32x4_t WrapSignedNeon(int32x4_t val, i32 bits) noexcept {
    const int32x4_t sign = vdupq_n_s32(1 << (bits - 1));
    const int32x4_t mask = vdupq_n_s32((1 << bits) - 1);
    return vsubq_s32(vandq_s32(vaddq_s32(val, sign), mask), sign);
}

int16x8_t ClampAndPackRowNeon(int32x4_t lo, int32x4_t hi) noexcept {
    const int32x4_t bias = vdupq_n_s32(kIdctBias);
    const int32x4_t lo_s = vshrq_n_s32(vaddq_s32(WrapSignedNeon(lo, kIdctHorizontalBits), bias), kIdctOutShift);
    const int32x4_t hi_s = vshrq_n_s32(vaddq_s32(WrapSignedNeon(hi, kIdctHorizontalBits), bias), kIdctOutShift);
    const int32x4_t min_v = vdupq_n_s32(kSignedByteMin);
    const int32x4_t max_v = vdupq_n_s32(kSignedByteMax);
    const int16x4_t lo_c = vmovn_s32(vminq_s32(vmaxq_s32(lo_s, min_v), max_v));
    const int16x4_t hi_c = vmovn_s32(vminq_s32(vmaxq_s32(hi_s, min_v), max_v));
    return vcombine_s16(lo_c, hi_c);
}

void Idct2dSingleColNeon(const Block& coeff, u32 rows, Block& output) noexcept {
    int32x4_t v_lo = vdupq_n_s32(0);
    int32x4_t v_hi = vdupq_n_s32(0);
    while (rows != 0u) {
        const auto freq = static_cast<usize>(std::countr_zero(rows));
        rows &= rows - 1u;
        const int32x4_t v = vdupq_n_s32(i32{coeff[freq * kBlockDim]});
        const i32* v_row = kVertBasis.data() + freq * kBlockDim;
        v_lo = vaddq_s32(v_lo, vshrq_n_s32(vmulq_s32(v, vld1q_s32(v_row)), kIdctProductShift));
        v_hi = vaddq_s32(v_hi, vshrq_n_s32(vmulq_s32(v, vld1q_s32(v_row + 4u)), kIdctProductShift));
    }
    const int32x4_t h0 = vdupq_n_s32(kHorizBasis[0]);
    const int32x4_t p_lo = vshrq_n_s32(
        vmulq_s32(WrapSignedNeon(vshrq_n_s32(v_lo, kIdctVerticalOutShift), kIdctVerticalBits), h0), kIdctProductShift);
    const int32x4_t p_hi = vshrq_n_s32(
        vmulq_s32(WrapSignedNeon(vshrq_n_s32(v_hi, kIdctVerticalOutShift), kIdctVerticalBits), h0), kIdctProductShift);
    alignas(kSimdAlign16) std::array<i16, kBlockDim> col_px{};
    vst1q_s16(col_px.data(), ClampAndPackRowNeon(p_lo, p_hi));
    for (usize y = 0u; y < kBlockDim; ++y) {
        vst1q_s16(output.data() + y * kBlockDim, vdupq_n_s16(col_px[y]));
    }
}

void Idct2dNeon(const Block& coeff, u8 nonzero_cols, u64 col_rows, Block& output) noexcept {
    if (nonzero_cols == 1u) {
        Idct2dSingleColNeon(coeff, static_cast<u32>(col_rows & kRowBitMask), output);
        return;
    }
    std::array<int32x4_t, kBlockDim> sums_lo{};
    std::array<int32x4_t, kBlockDim> sums_hi{};
    for (usize y = 0u; y < kBlockDim; ++y) {
        sums_lo[y] = vdupq_n_s32(0);
        sums_hi[y] = vdupq_n_s32(0);
    }
    u32 cols = nonzero_cols;
    while (cols != 0u) {
        const auto col = static_cast<usize>(std::countr_zero(cols));
        cols &= cols - 1u;
        const i32* h_row = kHorizBasis.data() + col * kBlockDim;
        const int32x4_t h_lo = vld1q_s32(h_row);
        const int32x4_t h_hi = vld1q_s32(h_row + 4u);
        u32 rows = static_cast<u32>((col_rows >> (col * kBlockDim)) & kRowBitMask);
        int32x4_t v_lo = vdupq_n_s32(0);
        int32x4_t v_hi = vdupq_n_s32(0);
        while (rows != 0u) {
            const auto freq = static_cast<usize>(std::countr_zero(rows));
            rows &= rows - 1u;
            const int32x4_t v = vdupq_n_s32(i32{coeff[freq * kBlockDim + col]});
            const i32* v_row = kVertBasis.data() + freq * kBlockDim;
            v_lo = vaddq_s32(v_lo, vshrq_n_s32(vmulq_s32(v, vld1q_s32(v_row)), kIdctProductShift));
            v_hi = vaddq_s32(v_hi, vshrq_n_s32(vmulq_s32(v, vld1q_s32(v_row + 4u)), kIdctProductShift));
        }
        alignas(kSimdAlign16) std::array<i32, kBlockDim> wrapped{};
        vst1q_s32(wrapped.data(), WrapSignedNeon(vshrq_n_s32(v_lo, kIdctVerticalOutShift), kIdctVerticalBits));
        vst1q_s32(wrapped.data() + 4u, WrapSignedNeon(vshrq_n_s32(v_hi, kIdctVerticalOutShift), kIdctVerticalBits));
        for (usize y = 0u; y < kBlockDim; ++y) {
            const int32x4_t vy = vdupq_n_s32(wrapped[y]);
            sums_lo[y] = vaddq_s32(sums_lo[y], vshrq_n_s32(vmulq_s32(vy, h_lo), kIdctProductShift));
            sums_hi[y] = vaddq_s32(sums_hi[y], vshrq_n_s32(vmulq_s32(vy, h_hi), kIdctProductShift));
        }
    }
    for (usize y = 0u; y < kBlockDim; ++y) {
        vst1q_s16(output.data() + y * kBlockDim, ClampAndPackRowNeon(sums_lo[y], sums_hi[y]));
    }
}

#endif // BOF3_MDEC_HAS_NEON

#if BOF3_MDEC_HAS_WASM
v128_t WrapSignedWasm(v128_t val, i32 bits) noexcept {
    const v128_t sign = wasm_i32x4_splat(1 << (bits - 1));
    const v128_t mask = wasm_i32x4_splat((1 << bits) - 1);
    return wasm_i32x4_sub(wasm_v128_and(wasm_i32x4_add(val, sign), mask), sign);
}

void Idct2dWasm(const Block& coeff, u8 nonzero_cols, u64 col_rows, Block& output) noexcept {
    if (nonzero_cols == 1u) {
        Idct2dSingleColScalar(coeff, static_cast<u32>(col_rows & kRowBitMask), output);
        return;
    }
    std::array<v128_t, kBlockDim> sums_lo{};
    std::array<v128_t, kBlockDim> sums_hi{};
    for (usize y = 0u; y < kBlockDim; ++y) {
        sums_lo[y] = wasm_i32x4_splat(0);
        sums_hi[y] = wasm_i32x4_splat(0);
    }
    u32 cols = nonzero_cols;
    while (cols != 0u) {
        const auto col = static_cast<usize>(std::countr_zero(cols));
        cols &= cols - 1u;
        const i32* h_row = kHorizBasis.data() + col * kBlockDim;
        const v128_t h_lo = wasm_v128_load(h_row);
        const v128_t h_hi = wasm_v128_load(h_row + 4u);
        u32 rows = static_cast<u32>((col_rows >> (col * kBlockDim)) & kRowBitMask);
        v128_t v_lo = wasm_i32x4_splat(0);
        v128_t v_hi = wasm_i32x4_splat(0);
        while (rows != 0u) {
            const auto freq = static_cast<usize>(std::countr_zero(rows));
            rows &= rows - 1u;
            const v128_t v = wasm_i32x4_splat(i32{coeff[freq * kBlockDim + col]});
            const i32* v_row = kVertBasis.data() + freq * kBlockDim;
            v_lo = wasm_i32x4_add(v_lo, wasm_i32x4_shr(wasm_i32x4_mul(v, wasm_v128_load(v_row)), kIdctProductShift));
            v_hi =
                wasm_i32x4_add(v_hi, wasm_i32x4_shr(wasm_i32x4_mul(v, wasm_v128_load(v_row + 4u)), kIdctProductShift));
        }
        alignas(kSimdAlign16) std::array<i32, kBlockDim> wrapped{};
        wasm_v128_store(wrapped.data(), WrapSignedWasm(wasm_i32x4_shr(v_lo, kIdctVerticalOutShift), kIdctVerticalBits));
        wasm_v128_store(wrapped.data() + 4u,
                        WrapSignedWasm(wasm_i32x4_shr(v_hi, kIdctVerticalOutShift), kIdctVerticalBits));
        for (usize y = 0u; y < kBlockDim; ++y) {
            const v128_t vy = wasm_i32x4_splat(wrapped[y]);
            sums_lo[y] = wasm_i32x4_add(sums_lo[y], wasm_i32x4_shr(wasm_i32x4_mul(vy, h_lo), kIdctProductShift));
            sums_hi[y] = wasm_i32x4_add(sums_hi[y], wasm_i32x4_shr(wasm_i32x4_mul(vy, h_hi), kIdctProductShift));
        }
    }
    const v128_t bias = wasm_i32x4_splat(kIdctBias);
    const v128_t min_v = wasm_i32x4_splat(kSignedByteMin);
    const v128_t max_v = wasm_i32x4_splat(kSignedByteMax);
    for (usize y = 0u; y < kBlockDim; ++y) {
        const v128_t lo = wasm_i32x4_min(
            wasm_i32x4_max(
                wasm_i32x4_shr(wasm_i32x4_add(WrapSignedWasm(sums_lo[y], kIdctHorizontalBits), bias), kIdctOutShift),
                min_v),
            max_v);
        const v128_t hi = wasm_i32x4_min(
            wasm_i32x4_max(
                wasm_i32x4_shr(wasm_i32x4_add(WrapSignedWasm(sums_hi[y], kIdctHorizontalBits), bias), kIdctOutShift),
                min_v),
            max_v);
        wasm_v128_store(output.data() + y * kBlockDim, wasm_i16x8_narrow_i32x4(lo, hi));
    }
}
#endif

using IdctFn = void (*)(const Block&, u8, u64, Block&) noexcept;

IdctFn SelectIdct() noexcept {
#if BOF3_MDEC_X86_ATTR || BOF3_MDEC_MSVC_X86
    const ::core::CpuCapabilities& caps = ::core::CpuFeatures();
    if (caps.has_avx2) return &Idct2dAvx2;
    if (caps.has_sse2) return &Idct2dSse2;
#elif BOF3_MDEC_HAS_NEON
    return &Idct2dNeon;
#elif BOF3_MDEC_HAS_WASM
    return &Idct2dWasm;
#endif
    return &Idct2dScalar;
}

} // namespace

void Idct2dScalar(const Block& coeff, u8 nonzero_cols, u64 col_rows, Block& output) noexcept {
    if (nonzero_cols == 1u) {
        Idct2dSingleColScalar(coeff, static_cast<u32>(col_rows & kRowBitMask), output);
        return;
    }
    std::array<std::array<i32, kBlockDim>, kBlockDim> sums{};
    u32 cols = nonzero_cols;
    while (cols != 0u) {
        const auto col = static_cast<usize>(std::countr_zero(cols));
        cols &= cols - 1u;
        const u32 rows = static_cast<u32>((col_rows >> (col * kBlockDim)) & kRowBitMask);
        AccumulateColumnScalar(coeff, col, rows, sums);
    }
    for (usize y = 0u; y < kBlockDim; ++y) {
        const usize base = y * kBlockDim;
        for (usize x = 0u; x < kBlockDim; ++x) output[base + x] = ClampIdctPixel(sums[y][x]);
    }
}

void Idct2d(const Block& coeff, u8 nonzero_cols, u64 col_rows, Block& output) noexcept {
    static const IdctFn k_fn = SelectIdct();
    k_fn(coeff, nonzero_cols, col_rows, output);
}

} // namespace bof3::assets::codecs::mdec::detail
