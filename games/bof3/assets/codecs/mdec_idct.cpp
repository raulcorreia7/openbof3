#include "mdec_internal.hpp"

#include <bit>

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define BOF3_MDEC_HAS_X86_AVX2_TARGET 1
#else
  #define BOF3_MDEC_HAS_X86_AVX2_TARGET 0
#endif

#if defined(__ARM_NEON) || defined(__aarch64__)
  #include <arm_neon.h>
  #define BOF3_MDEC_HAS_NEON 1
#else
  #define BOF3_MDEC_HAS_NEON 0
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
constexpr usize kSimdAlign16 = 16u;
constexpr usize kSimdAlign32 = 32u;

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

#if BOF3_MDEC_HAS_X86_AVX2_TARGET

[[nodiscard]] bool CpuSupportsAvx2() noexcept {
    static const bool supported = []() noexcept {
        __builtin_cpu_init();
        return __builtin_cpu_supports("avx2") != 0;
    }();
    return supported;
}

__attribute__((target("avx2"))) __m256i WrapSignedAvx2(__m256i val, i32 bits) noexcept {
    const __m256i sign = _mm256_set1_epi32(1 << (bits - 1));
    const __m256i mask = _mm256_set1_epi32((1 << bits) - 1);
    return _mm256_sub_epi32(_mm256_and_si256(_mm256_add_epi32(val, sign), mask), sign);
}

__attribute__((target("avx2"))) __m128i ClampAndPackRowAvx2(__m256i sum) noexcept {
    const __m256i wrapped = WrapSignedAvx2(sum, kIdctHorizontalBits);
    const __m256i shifted = _mm256_srai_epi32(_mm256_add_epi32(wrapped, _mm256_set1_epi32(kIdctBias)), kIdctOutShift);
    const __m256i clamped = _mm256_min_epi32(_mm256_max_epi32(shifted, _mm256_set1_epi32(kSignedByteMin)),
                                             _mm256_set1_epi32(kSignedByteMax));
    const __m256i packed = _mm256_packs_epi32(clamped, clamped);
    const __m256i ordered = _mm256_permute4x64_epi64(packed, 0xD8);
    return _mm256_castsi256_si128(ordered);
}

__attribute__((target("avx2"))) void Idct2dSingleColAvx2(const Block& coeff, u32 rows, Block& output) noexcept {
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
    alignas(kSimdAlign16) std::array<i16, kBlockDim> col_px{};
    _mm_store_si128(reinterpret_cast<__m128i*>(col_px.data()), ClampAndPackRowAvx2(h_prod));
    for (usize y = 0u; y < kBlockDim; ++y) {
        const __m128i row_px = _mm_set1_epi16(col_px[y]);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output.data() + y * kBlockDim), row_px);
    }
}

__attribute__((target("avx2"))) void Idct2dAvx2(const Block& coeff, u8 nonzero_cols, u64 col_rows,
                                                Block& output) noexcept {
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
        alignas(kSimdAlign32) std::array<i32, kBlockDim> wrapped{};
        _mm256_store_si256(reinterpret_cast<__m256i*>(wrapped.data()),
                           WrapSignedAvx2(_mm256_srai_epi32(vert, kIdctVerticalOutShift), kIdctVerticalBits));
        for (usize y = 0u; y < kBlockDim; ++y) {
            const __m256i vy = _mm256_set1_epi32(wrapped[y]);
            sums[y] = _mm256_add_epi32(sums[y], _mm256_srai_epi32(_mm256_mullo_epi32(vy, h_vec), kIdctProductShift));
        }
    }

    for (usize y = 0u; y < kBlockDim; ++y) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output.data() + y * kBlockDim), ClampAndPackRowAvx2(sums[y]));
    }
}

#endif // BOF3_MDEC_HAS_X86_AVX2_TARGET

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

void Idct2dNeon(const Block& coeff, u8 nonzero_cols, u64 col_rows, Block& output) noexcept {
    if (nonzero_cols == 1u) {
        Idct2dSingleColScalar(coeff, static_cast<u32>(col_rows & 0xFFu), output);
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
        u32 rows = static_cast<u32>((col_rows >> (col * kBlockDim)) & 0xFFu);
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
        alignas(16) std::array<i32, kBlockDim> wrapped{};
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
#if BOF3_MDEC_HAS_X86_AVX2_TARGET
    if (CpuSupportsAvx2()) {
        Idct2dAvx2(coeff, nonzero_cols, col_rows, output);
        return;
    }
#elif BOF3_MDEC_HAS_NEON
    Idct2dNeon(coeff, nonzero_cols, col_rows, output);
    return;
#endif
    Idct2dScalar(coeff, nonzero_cols, col_rows, output);
}

} // namespace bof3::assets::codecs::mdec::detail
