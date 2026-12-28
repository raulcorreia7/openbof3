#include <engine/core/hardware_caps.hpp>

#include "mdec_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define BOF3_YCBCR_X86_ATTR 1
#else
  #define BOF3_YCBCR_X86_ATTR 0
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <immintrin.h>
  #define BOF3_YCBCR_MSVC_X86 1
#else
  #define BOF3_YCBCR_MSVC_X86 0
#endif

#if defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define BOF3_YCBCR_NEON 1
#else
  #define BOF3_YCBCR_NEON 0
#endif

#if defined(__wasm_simd128__)
  #include <wasm_simd128.h>
  #define BOF3_YCBCR_WASM 1
#else
  #define BOF3_YCBCR_WASM 0
#endif

namespace bof3::assets::codecs::mdec::detail {
namespace {

constexpr usize kAlign16 = 16u;
constexpr usize kAlign32 = 32u;
constexpr usize kRgb24Stride = 3u;
constexpr usize kRgba8Stride = 4u;
constexpr usize kRowPixels = 16u;

using core::byte;
using core::i16;
using core::i32;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

constexpr i32 kCrToR = 359;
constexpr i32 kCbToG = -88;
constexpr i32 kCrToG = -183;
constexpr i32 kGreenAlignMask = ~31;
constexpr i32 kCbToB = 454;
constexpr i32 kHalfOffset = 256;
constexpr i32 kWrapModMask = 511;
constexpr i32 kMaxChannel = 255;
constexpr u32 kOpaqueAlpha = 0xFF000000u;

struct RowChroma {
    alignas(kAlign16) std::array<i16, kBlockDim> r_hi{};
    alignas(kAlign16) std::array<i16, kBlockDim> r_carry{};
    alignas(kAlign16) std::array<i16, kBlockDim> g_hi{};
    alignas(kAlign16) std::array<i16, kBlockDim> g_carry{};
    alignas(kAlign16) std::array<i16, kBlockDim> b_hi{};
    alignas(kAlign16) std::array<i16, kBlockDim> b_carry{};
};

void FillRowChroma(const Block& cr, const Block& cb, bool cr_dc, bool cb_dc, i16 cr_val, i16 cb_val, usize c_row,
                   RowChroma& out) noexcept {
    for (usize qx = 0u; qx < kRgba8Stride; ++qx) {
        const i32 red = cr_dc ? cr_val : cr[c_row + qx];
        const i32 blue = cb_dc ? cb_val : cb[c_row + qx];
        const i32 chr_r = kCrToR * red;
        const i32 chr_g = kCbToG * blue + ((kCrToG * red) & kGreenAlignMask);
        const i32 chr_b = kCbToB * blue;
        const auto rh = static_cast<i16>((chr_r >> kIdctOutShift) + kHalfOffset);
        const auto rc = static_cast<i16>((chr_r >> 7) & 1);
        const auto gh = static_cast<i16>((chr_g >> kIdctOutShift) + kHalfOffset);
        const auto gc = static_cast<i16>((chr_g >> 7) & 1);
        const auto bh = static_cast<i16>((chr_b >> kIdctOutShift) + kHalfOffset);
        const auto bc = static_cast<i16>((chr_b >> 7) & 1);
        out.r_hi[qx * 2u] = rh;
        out.r_hi[qx * 2u + 1u] = rh;
        out.r_carry[qx * 2u] = rc;
        out.r_carry[qx * 2u + 1u] = rc;
        out.g_hi[qx * 2u] = gh;
        out.g_hi[qx * 2u + 1u] = gh;
        out.g_carry[qx * 2u] = gc;
        out.g_carry[qx * 2u + 1u] = gc;
        out.b_hi[qx * 2u] = bh;
        out.b_hi[qx * 2u + 1u] = bh;
        out.b_carry[qx * 2u] = bc;
        out.b_carry[qx * 2u + 1u] = bc;
    }
}

[[nodiscard]] inline u8 EvalChannelScalar(i32 luma, i32 hi, i32 carry) noexcept {
    const i32 idx = ((luma + hi) & kWrapModMask) + carry;
    return static_cast<u8>(std::clamp(idx - kIdctBias, 0, kMaxChannel));
}

#if BOF3_YCBCR_X86_ATTR || BOF3_YCBCR_MSVC_X86

struct ChromaRegs128 {
    __m128i r_hi;
    __m128i r_cy;
    __m128i g_hi;
    __m128i g_cy;
    __m128i b_hi;
    __m128i b_cy;
};

  #if BOF3_YCBCR_X86_ATTR
__attribute__((target("sse2"), always_inline)) inline
  #endif
    __m128i MulI16ToI32Sse2(__m128i a4, __m128i b4) noexcept {
    return _mm_unpacklo_epi16(_mm_mullo_epi16(a4, b4), _mm_mulhi_epi16(a4, b4));
}

  #if BOF3_YCBCR_X86_ATTR
__attribute__((target("sse2"), always_inline)) inline
  #endif
    void SplitHiCarrySse2(__m128i chr4, __m128i v_half, __m128i v_one, __m128i& hi8, __m128i& cy8) noexcept {
    const __m128i hi4 = _mm_add_epi32(_mm_srai_epi32(chr4, kIdctOutShift), v_half);
    const __m128i cy4 = _mm_and_si128(_mm_srai_epi32(chr4, 7), v_one);
    const __m128i packed = _mm_packs_epi32(hi4, cy4);
    hi8 = _mm_unpacklo_epi16(packed, packed);
    cy8 = _mm_unpackhi_epi16(packed, packed);
}

  #if BOF3_YCBCR_X86_ATTR
__attribute__((target("sse2"), always_inline)) inline
  #endif
    ChromaRegs128 BuildChromaRegsSse2(const Block& cr, const Block& cb, bool cr_dc, bool cb_dc, i16 cr_val, i16 cb_val,
                                      usize c_row) noexcept {
    const __m128i red4 =
        cr_dc ? _mm_set1_epi16(cr_val) : _mm_loadl_epi64(reinterpret_cast<const __m128i*>(cr.data() + c_row));
    const __m128i blue4 =
        cb_dc ? _mm_set1_epi16(cb_val) : _mm_loadl_epi64(reinterpret_cast<const __m128i*>(cb.data() + c_row));
    const __m128i chr_r = MulI16ToI32Sse2(red4, _mm_set1_epi16(static_cast<i16>(kCrToR)));
    const __m128i chr_g = _mm_add_epi32(MulI16ToI32Sse2(blue4, _mm_set1_epi16(static_cast<i16>(kCbToG))),
                                        _mm_and_si128(MulI16ToI32Sse2(red4, _mm_set1_epi16(static_cast<i16>(kCrToG))),
                                                      _mm_set1_epi32(kGreenAlignMask)));
    const __m128i chr_b = MulI16ToI32Sse2(blue4, _mm_set1_epi16(static_cast<i16>(kCbToB)));
    const __m128i v_half = _mm_set1_epi32(kHalfOffset);
    const __m128i v_one = _mm_set1_epi32(1);
    ChromaRegs128 out{};
    SplitHiCarrySse2(chr_r, v_half, v_one, out.r_hi, out.r_cy);
    SplitHiCarrySse2(chr_g, v_half, v_one, out.g_hi, out.g_cy);
    SplitHiCarrySse2(chr_b, v_half, v_one, out.b_hi, out.b_cy);
    return out;
}

  #if BOF3_YCBCR_X86_ATTR
__attribute__((target("sse2"), always_inline)) inline
  #endif
    void ConvertRowRgba8Sse2(byte* dst, const i16* y_row, const ChromaRegs128& rc) noexcept {
    const __m128i y = _mm_loadu_si128(reinterpret_cast<const __m128i*>(y_row));
    const __m128i mask = _mm_set1_epi16(kWrapModMask);
    const __m128i bias = _mm_set1_epi16(kIdctBias);
    const __m128i r16 = _mm_sub_epi16(_mm_add_epi16(_mm_and_si128(_mm_add_epi16(y, rc.r_hi), mask), rc.r_cy), bias);
    const __m128i g16 = _mm_sub_epi16(_mm_add_epi16(_mm_and_si128(_mm_add_epi16(y, rc.g_hi), mask), rc.g_cy), bias);
    const __m128i b16 = _mm_sub_epi16(_mm_add_epi16(_mm_and_si128(_mm_add_epi16(y, rc.b_hi), mask), rc.b_cy), bias);
    const __m128i r8 = _mm_packus_epi16(r16, r16);
    const __m128i g8 = _mm_packus_epi16(g16, g16);
    const __m128i b8 = _mm_packus_epi16(b16, b16);
    const __m128i a8 = _mm_set1_epi8(static_cast<char>(0xFFu));
    const __m128i rg = _mm_unpacklo_epi8(r8, g8);
    const __m128i ba = _mm_unpacklo_epi8(b8, a8);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(dst), _mm_unpacklo_epi16(rg, ba));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + kRowPixels), _mm_unpackhi_epi16(rg, ba));
}

  #if BOF3_YCBCR_X86_ATTR
__attribute__((target("sse2")))
  #endif
void ConvertYcbcrSubblockRgba8Sse2(byte* base, usize row_stride, const Block& cr, const Block& cb, bool cr_dc,
                                   bool cb_dc, i16 cr_val, i16 cb_val, usize chroma_offset,
                                   const Block& y_blk) noexcept {
    if (cr_dc && cb_dc) {
        const ChromaRegs128 rc = BuildChromaRegsSse2(cr, cb, true, true, cr_val, cb_val, 0u);
        for (usize y = 0u; y < kBlockDim; ++y) {
            ConvertRowRgba8Sse2(base + y * row_stride, y_blk.data() + y * kBlockDim, rc);
        }
        return;
    }
    for (usize qy = 0u; qy < kRgba8Stride; ++qy) {
        const ChromaRegs128 rc =
            BuildChromaRegsSse2(cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset + qy * kBlockDim);
        byte* row0 = base + qy * 2u * row_stride;
        ConvertRowRgba8Sse2(row0, y_blk.data() + qy * 2u * kBlockDim, rc);
        ConvertRowRgba8Sse2(row0 + row_stride, y_blk.data() + (qy * 2u + 1u) * kBlockDim, rc);
    }
}

struct ChromaRegs256 {
    __m256i r_hi;
    __m256i r_cy;
    __m256i g_hi;
    __m256i g_cy;
    __m256i b_hi;
    __m256i b_cy;
};

  #if BOF3_YCBCR_X86_ATTR
__attribute__((target("avx2"), always_inline)) inline
  #endif
    void SplitHiCarryAvx2(__m128i chr4, __m128i v_half, __m128i v_one, __m256i& hi16, __m256i& cy16) noexcept {
    const __m128i hi4 = _mm_add_epi32(_mm_srai_epi32(chr4, kIdctOutShift), v_half);
    const __m128i cy4 = _mm_and_si128(_mm_srai_epi32(chr4, 7), v_one);
    const __m128i packed = _mm_packs_epi32(hi4, cy4);
    const __m128i hi8 = _mm_unpacklo_epi16(packed, packed);
    const __m128i cy8 = _mm_unpackhi_epi16(packed, packed);
    hi16 = _mm256_inserti128_si256(_mm256_castsi128_si256(hi8), hi8, 1);
    cy16 = _mm256_inserti128_si256(_mm256_castsi128_si256(cy8), cy8, 1);
}

  #if BOF3_YCBCR_X86_ATTR
__attribute__((target("avx2"), always_inline)) inline
  #endif
    ChromaRegs256 BuildChromaRegsAvx2(const Block& cr, const Block& cb, bool cr_dc, bool cb_dc, i16 cr_val, i16 cb_val,
                                      usize c_row) noexcept {
    const __m128i red4 = cr_dc
                             ? _mm_set1_epi32(i32{cr_val})
                             : _mm_cvtepi16_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(cr.data() + c_row)));
    const __m128i blue4 =
        cb_dc ? _mm_set1_epi32(i32{cb_val})
              : _mm_cvtepi16_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(cb.data() + c_row)));
    const __m128i chr_r = _mm_mullo_epi32(red4, _mm_set1_epi32(kCrToR));
    const __m128i chr_g =
        _mm_add_epi32(_mm_mullo_epi32(blue4, _mm_set1_epi32(kCbToG)),
                      _mm_and_si128(_mm_mullo_epi32(red4, _mm_set1_epi32(kCrToG)), _mm_set1_epi32(kGreenAlignMask)));
    const __m128i chr_b = _mm_mullo_epi32(blue4, _mm_set1_epi32(kCbToB));
    const __m128i v_half = _mm_set1_epi32(kHalfOffset);
    const __m128i v_one = _mm_set1_epi32(1);
    ChromaRegs256 out{};
    SplitHiCarryAvx2(chr_r, v_half, v_one, out.r_hi, out.r_cy);
    SplitHiCarryAvx2(chr_g, v_half, v_one, out.g_hi, out.g_cy);
    SplitHiCarryAvx2(chr_b, v_half, v_one, out.b_hi, out.b_cy);
    return out;
}

  #if BOF3_YCBCR_X86_ATTR
__attribute__((target("avx2"), always_inline)) inline
  #endif
    void ConvertTwoRowsRgba8Avx2(byte* row0, byte* row1, const i16* y_pair, const ChromaRegs256& rc) noexcept {
    const __m256i y = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(y_pair));
    const __m256i mask = _mm256_set1_epi16(kWrapModMask);
    const __m256i bias = _mm256_set1_epi16(kIdctBias);

    const __m256i r16 =
        _mm256_sub_epi16(_mm256_add_epi16(_mm256_and_si256(_mm256_add_epi16(y, rc.r_hi), mask), rc.r_cy), bias);
    const __m256i g16 =
        _mm256_sub_epi16(_mm256_add_epi16(_mm256_and_si256(_mm256_add_epi16(y, rc.g_hi), mask), rc.g_cy), bias);
    const __m256i b16 =
        _mm256_sub_epi16(_mm256_add_epi16(_mm256_and_si256(_mm256_add_epi16(y, rc.b_hi), mask), rc.b_cy), bias);
    // packus_epi16 operates in-lane: lo 64b of lane 0 = row0[0..7], lo 64b of lane 1 = row1[0..7].
    const __m256i r8 = _mm256_packus_epi16(r16, r16);
    const __m256i g8 = _mm256_packus_epi16(g16, g16);
    const __m256i b8 = _mm256_packus_epi16(b16, b16);
    const __m256i a8 = _mm256_set1_epi8(static_cast<char>(0xFFu));
    const __m256i rg = _mm256_unpacklo_epi8(r8, g8);
    const __m256i ba = _mm256_unpacklo_epi8(b8, a8);
    const __m256i rgba_lo = _mm256_unpacklo_epi16(rg, ba); // lane0: row0 px 0..3, lane1: row1 px 0..3
    const __m256i rgba_hi = _mm256_unpackhi_epi16(rg, ba); // lane0: row0 px 4..7, lane1: row1 px 4..7
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(row0), _mm256_permute2x128_si256(rgba_lo, rgba_hi, 0x20));
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(row1), _mm256_permute2x128_si256(rgba_lo, rgba_hi, 0x31));
}

  #if BOF3_YCBCR_X86_ATTR
__attribute__((target("avx2")))
  #endif
void ConvertYcbcrSubblockRgba8Avx2(byte* base, usize row_stride, const Block& cr, const Block& cb, bool cr_dc,
                                   bool cb_dc, i16 cr_val, i16 cb_val, usize chroma_offset,
                                   const Block& y_blk) noexcept {
    if (cr_dc && cb_dc) {
        const i32 chr_r = kCrToR * i32{cr_val};
        const i32 chr_g = kCbToG * i32{cb_val} + ((kCrToG * i32{cr_val}) & kGreenAlignMask);
        const i32 chr_b = kCbToB * i32{cb_val};
        const ChromaRegs256 rc{
            _mm256_set1_epi16(static_cast<i16>((chr_r >> kIdctOutShift) + kHalfOffset)),
            _mm256_set1_epi16(static_cast<i16>((chr_r >> 7) & 1)),
            _mm256_set1_epi16(static_cast<i16>((chr_g >> kIdctOutShift) + kHalfOffset)),
            _mm256_set1_epi16(static_cast<i16>((chr_g >> 7) & 1)),
            _mm256_set1_epi16(static_cast<i16>((chr_b >> kIdctOutShift) + kHalfOffset)),
            _mm256_set1_epi16(static_cast<i16>((chr_b >> 7) & 1)),
        };
        for (usize qy = 0u; qy < kRgba8Stride; ++qy) {
            byte* row0 = base + qy * 2u * row_stride;
            ConvertTwoRowsRgba8Avx2(row0, row0 + row_stride, y_blk.data() + qy * 2u * kBlockDim, rc);
        }
        return;
    }
    for (usize qy = 0u; qy < kRgba8Stride; ++qy) {
        const ChromaRegs256 rc =
            BuildChromaRegsAvx2(cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset + qy * kBlockDim);
        byte* row0 = base + qy * 2u * row_stride;
        ConvertTwoRowsRgba8Avx2(row0, row0 + row_stride, y_blk.data() + qy * 2u * kBlockDim, rc);
    }
}

#endif // BOF3_YCBCR_X86_ATTR || BOF3_YCBCR_MSVC_X86

#if BOF3_YCBCR_NEON
void ConvertRowRgba8Neon(byte* dst, const i16* y_row, const RowChroma& rc) noexcept {
    const int16x8_t y = vld1q_s16(y_row);
    const int16x8_t mask = vdupq_n_s16(kWrapModMask);
    const int16x8_t bias = vdupq_n_s16(kIdctBias);
    const uint8x8_t r8 = vqmovun_s16(vsubq_s16(
        vaddq_s16(vandq_s16(vaddq_s16(y, vld1q_s16(rc.r_hi.data())), mask), vld1q_s16(rc.r_carry.data())), bias));
    const uint8x8_t g8 = vqmovun_s16(vsubq_s16(
        vaddq_s16(vandq_s16(vaddq_s16(y, vld1q_s16(rc.g_hi.data())), mask), vld1q_s16(rc.g_carry.data())), bias));
    const uint8x8_t b8 = vqmovun_s16(vsubq_s16(
        vaddq_s16(vandq_s16(vaddq_s16(y, vld1q_s16(rc.b_hi.data())), mask), vld1q_s16(rc.b_carry.data())), bias));
    uint8x8x4_t rgba;
    rgba.val[0] = r8;
    rgba.val[1] = g8;
    rgba.val[2] = b8;
    rgba.val[3] = vdup_n_u8(0xFFu);
    vst4_u8(reinterpret_cast<u8*>(dst), rgba);
}

void ConvertYcbcrSubblockRgba8Neon(byte* base, usize row_stride, const Block& cr, const Block& cb, bool cr_dc,
                                   bool cb_dc, i16 cr_val, i16 cb_val, usize chroma_offset,
                                   const Block& y_blk) noexcept {
    RowChroma rc{};
    if (cr_dc && cb_dc) {
        FillRowChroma(cr, cb, true, true, cr_val, cb_val, 0u, rc);
        for (usize y = 0u; y < kBlockDim; ++y) {
            ConvertRowRgba8Neon(base + y * row_stride, y_blk.data() + y * kBlockDim, rc);
        }
        return;
    }
    for (usize qy = 0u; qy < kRgba8Stride; ++qy) {
        FillRowChroma(cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset + qy * kBlockDim, rc);
        byte* row0 = base + qy * 2u * row_stride;
        ConvertRowRgba8Neon(row0, y_blk.data() + qy * 2u * kBlockDim, rc);
        ConvertRowRgba8Neon(row0 + row_stride, y_blk.data() + (qy * 2u + 1u) * kBlockDim, rc);
    }
}
#endif

using YcbcrSubblockFn = void (*)(byte*, usize, const Block&, const Block&, bool, bool, i16, i16, usize,
                                 const Block&) noexcept;

YcbcrSubblockFn SelectYcbcrRgba8() noexcept {
#if BOF3_YCBCR_X86_ATTR || BOF3_YCBCR_MSVC_X86
    const ::core::CpuCapabilities& caps = ::core::CpuFeatures();
    if (caps.has_avx2) return &ConvertYcbcrSubblockRgba8Avx2;
    if (caps.has_sse2) return &ConvertYcbcrSubblockRgba8Sse2;
#elif BOF3_YCBCR_NEON
    return &ConvertYcbcrSubblockRgba8Neon;
#endif
    return &ConvertYcbcrSubblockRgba8Scalar;
}

} // namespace

void ConvertYcbcrSubblockRgba8Scalar(byte* base, usize row_stride, const Block& cr, const Block& cb, bool cr_dc,
                                     bool cb_dc, i16 cr_val, i16 cb_val, usize chroma_offset,
                                     const Block& y_blk) noexcept {
    RowChroma rc{};
    for (usize qy = 0u; qy < kRgba8Stride; ++qy) {
        if (qy == 0u || !cr_dc || !cb_dc) {
            FillRowChroma(cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset + qy * kBlockDim, rc);
        }
        for (usize sub = 0u; sub < 2u; ++sub) {
            const usize y = qy * 2u + sub;
            byte* row = base + y * row_stride;
            const usize y_row = y * kBlockDim;
            for (usize x = 0u; x < kBlockDim; ++x) {
                const i32 luma = y_blk[y_row + x];
                const u32 px = u32{EvalChannelScalar(luma, rc.r_hi[x], rc.r_carry[x])} |
                               (u32{EvalChannelScalar(luma, rc.g_hi[x], rc.g_carry[x])} << 8u) |
                               (u32{EvalChannelScalar(luma, rc.b_hi[x], rc.b_carry[x])} << kRowPixels) | kOpaqueAlpha;
                std::memcpy(row + x * kRgba8Stride, &px, sizeof(px));
            }
        }
    }
}

void ConvertYcbcrSubblockRgba8Simd(byte* base, usize row_stride, const Block& cr, const Block& cb, bool cr_dc,
                                   bool cb_dc, i16 cr_val, i16 cb_val, usize chroma_offset,
                                   const Block& y_blk) noexcept {
    static const YcbcrSubblockFn k_fn = SelectYcbcrRgba8();
    k_fn(base, row_stride, cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset, y_blk);
}

void ConvertYcbcrSubblockRgb24Scalar(byte* base, usize row_stride, const Block& cr, const Block& cb, bool cr_dc,
                                     bool cb_dc, i16 cr_val, i16 cb_val, usize chroma_offset,
                                     const Block& y_blk) noexcept {
    RowChroma rc{};
    for (usize qy = 0u; qy < kRgba8Stride; ++qy) {
        if (qy == 0u || !cr_dc || !cb_dc) {
            FillRowChroma(cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset + qy * kBlockDim, rc);
        }
        for (usize sub = 0u; sub < 2u; ++sub) {
            const usize y = qy * 2u + sub;
            byte* row = base + y * row_stride;
            const usize y_row = y * kBlockDim;
            for (usize x = 0u; x < kBlockDim; ++x) {
                const i32 luma = y_blk[y_row + x];
                row[x * kRgb24Stride] = static_cast<byte>(EvalChannelScalar(luma, rc.r_hi[x], rc.r_carry[x]));
                row[x * kRgb24Stride + 1u] = static_cast<byte>(EvalChannelScalar(luma, rc.g_hi[x], rc.g_carry[x]));
                row[x * kRgb24Stride + 2u] = static_cast<byte>(EvalChannelScalar(luma, rc.b_hi[x], rc.b_carry[x]));
            }
        }
    }
}

void ConvertYcbcrSubblockRgb24Simd(byte* base, usize row_stride, const Block& cr, const Block& cb, bool cr_dc,
                                   bool cb_dc, i16 cr_val, i16 cb_val, usize chroma_offset,
                                   const Block& y_blk) noexcept {
    // Reuse the RGBA8 SIMD kernel into a 256-byte L1 stack buffer when AVX2/SSE2/NEON is active,
    // or directly write RGB24 on scalar.
    alignas(kAlign32) std::array<byte, kBlockSize * kRgba8Stride> rgba_tmp{};
    ConvertYcbcrSubblockRgba8Simd(rgba_tmp.data(), kBlockDim * kRgba8Stride, cr, cb, cr_dc, cb_dc, cr_val, cb_val,
                                  chroma_offset, y_blk);
    for (usize y = 0u; y < kBlockDim; ++y) {
        const byte* src = rgba_tmp.data() + y * kBlockDim * kRgba8Stride;
        byte* dst = base + y * row_stride;
        for (usize x = 0u; x < kBlockDim; ++x) {
            dst[x * kRgb24Stride] = src[x * kRgba8Stride];
            dst[x * kRgb24Stride + 1u] = src[x * kRgba8Stride + 1u];
            dst[x * kRgb24Stride + 2u] = src[x * kRgba8Stride + 2u];
        }
    }
}

} // namespace bof3::assets::codecs::mdec::detail
