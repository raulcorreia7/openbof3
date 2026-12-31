#include <engine/core/hardware_caps.hpp>
#include <engine/core/math/pixel_simd.hpp>

#include <array>
#include <cstring>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define ENGINE_PIXEL_SIMD_X86_ATTR 1
#else
  #define ENGINE_PIXEL_SIMD_X86_ATTR 0
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <immintrin.h>
  #define ENGINE_PIXEL_SIMD_MSVC_X86 1
#else
  #define ENGINE_PIXEL_SIMD_MSVC_X86 0
#endif

#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define ENGINE_PIXEL_SIMD_NEON 1
#else
  #define ENGINE_PIXEL_SIMD_NEON 0
#endif

#if defined(__wasm_simd128__)
  #include <wasm_simd128.h>
  #define ENGINE_PIXEL_SIMD_WASM 1
#else
  #define ENGINE_PIXEL_SIMD_WASM 0
#endif

#if defined(__GNUC__) || defined(__clang__)
  #define ENGINE_PIXEL_RESTRICT __restrict__
#elif defined(_MSC_VER)
  #define ENGINE_PIXEL_RESTRICT __restrict
#else
  #define ENGINE_PIXEL_RESTRICT
#endif

namespace core {

namespace {

constexpr usize kRgb24Bytes = 3u;
constexpr usize kRgba8Bytes = 4u;
[[maybe_unused]] constexpr usize kSsePixels = 4u;
[[maybe_unused]] constexpr usize kSseRgb24Lookahead = 6u;
[[maybe_unused]] constexpr usize kAvxPixels = 8u;
[[maybe_unused]] constexpr usize kAvxRgb24Lookahead = 10u;
constexpr u8 kOpaqueAlpha = 0xFFu;
constexpr u16 kRgb5Mask = 31u;
constexpr u32 kGreenShift = 5u;
constexpr u32 kBlueShift = 10u;

// Exact 0-LSB lookup table for floor((v * 255) / 31) across v in [0..31].
alignas(32) constexpr std::array<u8, 32u> kRgb5To8Exact = {
    0u,   8u,   16u,  24u,  32u,  41u,  49u,  57u,  65u,  74u,  82u,  90u,  98u,  106u, 115u, 123u,
    131u, 139u, 148u, 156u, 164u, 172u, 180u, 189u, 197u, 205u, 213u, 222u, 230u, 238u, 246u, 255u,
};

using Unpack24Fn = void (*)(const u8*, u8*, usize) noexcept;
using Unpack555Fn = void (*)(const u16*, u8*, usize, bool) noexcept;
using ExpandClutFn = void (*)(const u8*, const u32*, u8*, usize) noexcept;

struct PixelDispatch {
    Unpack24Fn rgb24;
    Unpack555Fn rgb555;
    ExpandClutFn clut8;
    cstr name;
};

void UnpackRgb24ToRgba8Scalar(const u8* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst,
                              usize pixel_count) noexcept {
    for (usize i = 0u; i < pixel_count; ++i) {
        const usize s = i * 3u;
        const usize d = i * 4u;
        dst[d] = src[s];
        dst[d + 1u] = src[s + 1u];
        dst[d + 2u] = src[s + 2u];
        dst[d + kRgb24Bytes] = kOpaqueAlpha;
    }
}

void UnpackRgb555ToRgba8Scalar(const u16* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst, usize pixel_count,
                               bool zero_transparent) noexcept {
    for (usize i = 0u; i < pixel_count; ++i) {
        const u16 w = src[i];
        const usize d = i * 4u;
        if (zero_transparent && w == 0u) {
            dst[d] = 0u;
            dst[d + 1u] = 0u;
            dst[d + 2u] = 0u;
            dst[d + kRgb24Bytes] = 0u;
            continue;
        }
        dst[d] = kRgb5To8Exact[w & kRgb5Mask];
        dst[d + 1u] = kRgb5To8Exact[(w >> kGreenShift) & kRgb5Mask];
        dst[d + 2u] = kRgb5To8Exact[(w >> kBlueShift) & kRgb5Mask];
        dst[d + kRgb24Bytes] = kOpaqueAlpha;
    }
}

void ExpandClut8ToRgba8Scalar(const u8* ENGINE_PIXEL_RESTRICT indices, const u32* ENGINE_PIXEL_RESTRICT palette_rgba,
                              u8* ENGINE_PIXEL_RESTRICT dst, usize pixel_count) noexcept {
    constexpr usize kUnroll = 8u;
    usize i = 0u;
    for (; i + kUnroll <= pixel_count; i += kUnroll) {
        const std::array<u32, kUnroll> block{{
            palette_rgba[indices[i + 0u]],
            palette_rgba[indices[i + 1u]],
            palette_rgba[indices[i + 2u]],
            palette_rgba[indices[i + 3u]],
            palette_rgba[indices[i + 4u]],
            palette_rgba[indices[i + 5u]],
            palette_rgba[indices[i + 6u]],
            palette_rgba[indices[i + 7u]],
        }};
        std::memcpy(dst + i * kRgba8Bytes, block.data(), sizeof(block));
    }
    for (; i < pixel_count; ++i) {
        const u32 px = palette_rgba[indices[i]];
        std::memcpy(dst + i * kRgba8Bytes, &px, sizeof(px));
    }
}

#if ENGINE_PIXEL_SIMD_X86_ATTR || ENGINE_PIXEL_SIMD_MSVC_X86

  #if ENGINE_PIXEL_SIMD_X86_ATTR
__attribute__((target("ssse3")))
  #endif
__m128i Lookup5To8Ssse3(__m128i ch5, __m128i lut_lo, __m128i lut_hi) noexcept {
    // ch5 holds 5-bit values in [0..31] in bytes.
    // For v in [0..15]: lut_lo[v], while lut_hi[v - 16] has bit 7 set -> 0.
    // For v in [16..31]: bit 4 is set; XOR 0x90 puts bit 7=1 for lo and 0..15 for hi.
    const __m128i hi_mask = _mm_cmpgt_epi8(ch5, _mm_set1_epi8(15));
    const __m128i lo_val = _mm_shuffle_epi8(lut_lo, _mm_or_si128(ch5, hi_mask));
    const __m128i hi_idx = _mm_and_si128(ch5, _mm_set1_epi8(15));
    const __m128i hi_val = _mm_and_si128(_mm_shuffle_epi8(lut_hi, hi_idx), hi_mask);
    return _mm_or_si128(lo_val, hi_val);
}

  #if ENGINE_PIXEL_SIMD_X86_ATTR
__attribute__((target("ssse3")))
  #endif
void UnpackRgb24ToRgba8Ssse3(const u8* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst,
                             usize pixel_count) noexcept {
    const __m128i shuf = _mm_setr_epi8(0, 1, 2, -1, 3, 4, 5, -1, 6, 7, 8, -1, 9, 10, 11, -1);
    const __m128i alpha = _mm_set1_epi32(static_cast<i32>(0xFF000000u));
    usize i = 0u;
    for (; i + kSseRgb24Lookahead <= pixel_count; i += kSsePixels) {
        const __m128i in = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i * 3u));
        const __m128i out = _mm_or_si128(_mm_shuffle_epi8(in, shuf), alpha);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i * kRgba8Bytes), out);
    }
    UnpackRgb24ToRgba8Scalar(src + i * kRgb24Bytes, dst + i * kRgba8Bytes, pixel_count - i);
}

  #if ENGINE_PIXEL_SIMD_X86_ATTR
__attribute__((target("ssse3")))
  #endif
void UnpackRgb555ToRgba8Ssse3(const u16* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst, usize pixel_count,
                              bool zero_transparent) noexcept {
    const __m128i mask5 = _mm_set1_epi16(31);
    const __m128i lut_lo = _mm_load_si128(reinterpret_cast<const __m128i*>(kRgb5To8Exact.data()));
    const __m128i lut_hi = _mm_load_si128(reinterpret_cast<const __m128i*>(kRgb5To8Exact.data() + 16u));
    const __m128i a_opaque = _mm_set1_epi8(static_cast<char>(0xFFu));
    usize i = 0u;
    for (; i + kAvxPixels <= pixel_count; i += kAvxPixels) {
        const __m128i w = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
        const __m128i r5 = _mm_packus_epi16(_mm_and_si128(w, mask5), _mm_setzero_si128());
        const __m128i g5 = _mm_packus_epi16(_mm_and_si128(_mm_srli_epi16(w, 5), mask5), _mm_setzero_si128());
        const __m128i b5 = _mm_packus_epi16(_mm_and_si128(_mm_srli_epi16(w, 10), mask5), _mm_setzero_si128());
        const __m128i r8 = Lookup5To8Ssse3(r5, lut_lo, lut_hi);
        const __m128i g8 = Lookup5To8Ssse3(g5, lut_lo, lut_hi);
        const __m128i b8 = Lookup5To8Ssse3(b5, lut_lo, lut_hi);
        const __m128i rg = _mm_unpacklo_epi8(r8, g8);
        const __m128i ba = _mm_unpacklo_epi8(b8, a_opaque);
        __m128i lo = _mm_unpacklo_epi16(rg, ba);
        __m128i hi = _mm_unpackhi_epi16(rg, ba);
        if (zero_transparent) {
            const __m128i z16 = _mm_cmpeq_epi16(w, _mm_setzero_si128());
            lo = _mm_andnot_si128(_mm_unpacklo_epi16(z16, z16), lo);
            hi = _mm_andnot_si128(_mm_unpackhi_epi16(z16, z16), hi);
        }
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i * kRgba8Bytes), lo);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + (i + kSsePixels) * kRgba8Bytes), hi);
    }
    UnpackRgb555ToRgba8Scalar(src + i, dst + i * kRgba8Bytes, pixel_count - i, zero_transparent);
}

  #if ENGINE_PIXEL_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void UnpackRgb24ToRgba8Avx2(const u8* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst,
                            usize pixel_count) noexcept {
    const __m128i shuf = _mm_setr_epi8(0, 1, 2, -1, 3, 4, 5, -1, 6, 7, 8, -1, 9, 10, 11, -1);
    const __m128i alpha = _mm_set1_epi32(static_cast<i32>(0xFF000000u));
    usize i = 0u;
    for (; i + kAvxRgb24Lookahead <= pixel_count; i += kAvxPixels) {
        const __m128i in0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i * 3u));
        const __m128i in1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + (i + 4u) * 3u));
        const __m128i out0 = _mm_or_si128(_mm_shuffle_epi8(in0, shuf), alpha);
        const __m128i out1 = _mm_or_si128(_mm_shuffle_epi8(in1, shuf), alpha);
        const __m256i combined = _mm256_inserti128_si256(_mm256_castsi128_si256(out0), out1, 1);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i * kRgba8Bytes), combined);
    }
    UnpackRgb24ToRgba8Scalar(src + i * kRgb24Bytes, dst + i * kRgba8Bytes, pixel_count - i);
}

  #if ENGINE_PIXEL_SIMD_X86_ATTR
template <bool kZeroTransparent>
__attribute__((target("avx2")))
  #else
template <bool kZeroTransparent>
  #endif
void UnpackRgb555ToRgba8Avx2Impl(const u16* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst,
                                 usize pixel_count) noexcept {
    constexpr usize kAvx555Pixels = 16u;
    constexpr i16 kRgb5Mul1053 = 1053;
    constexpr int kRgb5Shift7 = 7;
    constexpr int kByteShift8 = 8;
    constexpr int kPermLo = 0x20;
    constexpr int kPermHi = 0x31;
    const __m256i mask5 = _mm256_set1_epi16(static_cast<i16>(kRgb5Mask));
    const __m256i mul1053 = _mm256_set1_epi16(kRgb5Mul1053);
    const __m256i alpha_hi = _mm256_set1_epi16(static_cast<i16>(0xFF00u));
    const __m256i zero = _mm256_setzero_si256();
    usize i = 0u;
    for (; i + kAvx555Pixels <= pixel_count; i += kAvx555Pixels) {
        const __m256i w = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i));
        const __m256i r5 = _mm256_and_si256(w, mask5);
        const __m256i g5 = _mm256_and_si256(_mm256_srli_epi16(w, static_cast<int>(kGreenShift)), mask5);
        const __m256i b5 = _mm256_and_si256(_mm256_srli_epi16(w, static_cast<int>(kBlueShift)), mask5);
        // Exact 0-LSB fixed-point: floor((v * 255) / 31) == (v * 1053) >> 7 for all v in [0..31].
        const __m256i r8 = _mm256_srli_epi16(_mm256_mullo_epi16(r5, mul1053), kRgb5Shift7);
        const __m256i g8 = _mm256_srli_epi16(_mm256_mullo_epi16(g5, mul1053), kRgb5Shift7);
        const __m256i b8 = _mm256_srli_epi16(_mm256_mullo_epi16(b5, mul1053), kRgb5Shift7);
        __m256i rg16 = _mm256_or_si256(r8, _mm256_slli_epi16(g8, kByteShift8));
        __m256i ba16 = _mm256_or_si256(b8, alpha_hi);
        if constexpr (kZeroTransparent) {
            const __m256i z16 = _mm256_cmpeq_epi16(w, zero);
            rg16 = _mm256_andnot_si256(z16, rg16);
            ba16 = _mm256_andnot_si256(z16, ba16);
        }
        const __m256i lo_lane = _mm256_unpacklo_epi16(rg16, ba16);
        const __m256i hi_lane = _mm256_unpackhi_epi16(rg16, ba16);
        const __m256i px0_7 = _mm256_permute2x128_si256(lo_lane, hi_lane, kPermLo);
        const __m256i px8_15 = _mm256_permute2x128_si256(lo_lane, hi_lane, kPermHi);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i * kRgba8Bytes), px0_7);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + (i + kAvxPixels) * kRgba8Bytes), px8_15);
    }
    UnpackRgb555ToRgba8Scalar(src + i, dst + i * kRgba8Bytes, pixel_count - i, kZeroTransparent);
}

  #if ENGINE_PIXEL_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void UnpackRgb555ToRgba8Avx2(const u16* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst, usize pixel_count,
                             bool zero_transparent) noexcept {
    if (zero_transparent) {
        UnpackRgb555ToRgba8Avx2Impl<true>(src, dst, pixel_count);
    } else {
        UnpackRgb555ToRgba8Avx2Impl<false>(src, dst, pixel_count);
    }
}

  #if ENGINE_PIXEL_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void ExpandClut8ToRgba8Avx2(const u8* ENGINE_PIXEL_RESTRICT indices, const u32* ENGINE_PIXEL_RESTRICT palette_rgba,
                            u8* ENGINE_PIXEL_RESTRICT dst, usize pixel_count) noexcept {
    constexpr usize kDualAvxPixels = kAvxPixels * 2u;
    const auto* const pal = reinterpret_cast<const i32*>(palette_rgba);
    usize i = 0u;
    for (; i + kDualAvxPixels <= pixel_count; i += kDualAvxPixels) {
        const __m128i idx16 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(indices + i));
        const __m256i idx_lo = _mm256_cvtepu8_epi32(idx16);
        const __m256i idx_hi = _mm256_cvtepu8_epi32(_mm_srli_si128(idx16, 8));
        const __m256i rgba_lo = _mm256_i32gather_epi32(pal, idx_lo, static_cast<int>(kRgba8Bytes));
        const __m256i rgba_hi = _mm256_i32gather_epi32(pal, idx_hi, static_cast<int>(kRgba8Bytes));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i * kRgba8Bytes), rgba_lo);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + (i + kAvxPixels) * kRgba8Bytes), rgba_hi);
    }
    for (; i + kAvxPixels <= pixel_count; i += kAvxPixels) {
        const __m128i idx8 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(indices + i));
        const __m256i idx32 = _mm256_cvtepu8_epi32(idx8);
        const __m256i rgba = _mm256_i32gather_epi32(pal, idx32, static_cast<int>(kRgba8Bytes));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i * kRgba8Bytes), rgba);
    }
    if (i < pixel_count) {
        ExpandClut8ToRgba8Scalar(indices + i, palette_rgba, dst + i * kRgba8Bytes, pixel_count - i);
    }
}

#endif // ENGINE_PIXEL_SIMD_X86_ATTR || ENGINE_PIXEL_SIMD_MSVC_X86

#if ENGINE_PIXEL_SIMD_NEON
void UnpackRgb24ToRgba8Neon(const u8* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst,
                            usize pixel_count) noexcept {
    const uint8x16_t alpha = vdupq_n_u8(0xFFu);
    usize i = 0u;
    for (; i + 16u <= pixel_count; i += 16u) {
        const uint8x16x3_t rgb = vld3q_u8(src + i * 3u);
        uint8x16x4_t rgba;
        rgba.val[0] = rgb.val[0];
        rgba.val[1] = rgb.val[1];
        rgba.val[2] = rgb.val[2];
        rgba.val[3] = alpha;
        vst4q_u8(dst + i * kRgba8Bytes, rgba);
    }
    UnpackRgb24ToRgba8Scalar(src + i * kRgb24Bytes, dst + i * kRgba8Bytes, pixel_count - i);
}
#endif

#if ENGINE_PIXEL_SIMD_WASM
void UnpackRgb24ToRgba8Wasm(const u8* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst,
                            usize pixel_count) noexcept {
    const v128_t alpha = wasm_u32x4_splat(0xFF000000u);
    usize i = 0u;
    for (; i + kSseRgb24Lookahead <= pixel_count; i += kSsePixels) {
        const v128_t in = wasm_v128_load(src + i * 3u);
        const v128_t shuffled = wasm_i8x16_shuffle(in, alpha, 0, 1, 2, 19, 3, 4, 5, 19, 6, 7, 8, 19, 9, 10, 11, 19);
        wasm_v128_store(dst + i * kRgba8Bytes, shuffled);
    }
    UnpackRgb24ToRgba8Scalar(src + i * kRgb24Bytes, dst + i * kRgba8Bytes, pixel_count - i);
}
#endif

PixelDispatch SelectPixelDispatch() noexcept {
    PixelDispatch d{&UnpackRgb24ToRgba8Scalar, &UnpackRgb555ToRgba8Scalar, &ExpandClut8ToRgba8Scalar, "Portable"};
#if ENGINE_PIXEL_SIMD_X86_ATTR || ENGINE_PIXEL_SIMD_MSVC_X86
    const CpuCapabilities& caps = CpuFeatures();
    if (caps.has_avx2) {
        return {&UnpackRgb24ToRgba8Avx2, &UnpackRgb555ToRgba8Avx2, &ExpandClut8ToRgba8Avx2, "CPU/AVX2"};
    }
    if (caps.has_ssse3) {
        return {&UnpackRgb24ToRgba8Ssse3, &UnpackRgb555ToRgba8Ssse3, &ExpandClut8ToRgba8Scalar, "CPU/SSSE3"};
    }
#elif ENGINE_PIXEL_SIMD_NEON
    d.rgb24 = &UnpackRgb24ToRgba8Neon;
    d.name = "CPU/NEON";
#elif ENGINE_PIXEL_SIMD_WASM
    d.rgb24 = &UnpackRgb24ToRgba8Wasm;
    d.name = "WASM/SIMD128";
#endif
    return d;
}

const PixelDispatch& ActivePixelDispatch() noexcept {
    static const PixelDispatch k_dispatch = SelectPixelDispatch();
    return k_dispatch;
}

} // namespace

void UnpackRgb24ToRgba8(const u8* src_rgb24, u8* dst_rgba8, usize pixel_count) noexcept {
    if (src_rgb24 == nullptr || dst_rgba8 == nullptr || pixel_count == 0u) return;
    ActivePixelDispatch().rgb24(src_rgb24, dst_rgba8, pixel_count);
}

void UnpackRgb555ToRgba8(const u16* src_rgb555, u8* dst_rgba8, usize pixel_count, bool zero_transparent) noexcept {
    if (src_rgb555 == nullptr || dst_rgba8 == nullptr || pixel_count == 0u) return;
    ActivePixelDispatch().rgb555(src_rgb555, dst_rgba8, pixel_count, zero_transparent);
}

void ExpandClut8ToRgba8(const u8* indices, const u32* palette_rgba, u8* dst_rgba8, usize pixel_count) noexcept {
    if (indices == nullptr || palette_rgba == nullptr || dst_rgba8 == nullptr || pixel_count == 0u) return;
    ActivePixelDispatch().clut8(indices, palette_rgba, dst_rgba8, pixel_count);
}

cstr PixelSimdTargetName() noexcept {
    return ActivePixelDispatch().name;
}

} // namespace core
