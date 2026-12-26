#include <engine/core/hardware_caps.hpp>
#include <engine/core/math/pixel_simd.hpp>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define ENGINE_PIXEL_SIMD_X86_ATTR 1
#else
  #define ENGINE_PIXEL_SIMD_X86_ATTR 0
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

using UnpackFn = void (*)(const u8*, u8*, usize) noexcept;

struct PixelDispatch {
    UnpackFn fn;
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
        dst[d + 3u] = 0xFFu;
    }
}

#if ENGINE_PIXEL_SIMD_X86_ATTR
// Each 16-byte load at src + i * 3 reads bytes [3*i .. 3*i + 15]; stop while 3*i + 16 <= 3*pixel_count (i + 6 <= N)
// so ASan never observes an out-of-bounds read past src + 3 * pixel_count.
__attribute__((target("ssse3"))) void UnpackRgb24ToRgba8Ssse3(const u8* ENGINE_PIXEL_RESTRICT src,
                                                              u8* ENGINE_PIXEL_RESTRICT dst,
                                                              usize pixel_count) noexcept {
    const __m128i shuf = _mm_setr_epi8(0, 1, 2, -1, 3, 4, 5, -1, 6, 7, 8, -1, 9, 10, 11, -1);
    const __m128i alpha = _mm_set1_epi32(static_cast<int>(0xFF000000u));
    usize i = 0u;
    for (; i + 6u <= pixel_count; i += 4u) {
        const __m128i in = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i * 3u));
        const __m128i out = _mm_or_si128(_mm_shuffle_epi8(in, shuf), alpha);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i * 4u), out);
    }
    UnpackRgb24ToRgba8Scalar(src + i * 3u, dst + i * 4u, pixel_count - i);
}

__attribute__((target("avx2"))) void UnpackRgb24ToRgba8Avx2(const u8* ENGINE_PIXEL_RESTRICT src,
                                                            u8* ENGINE_PIXEL_RESTRICT dst, usize pixel_count) noexcept {
    const __m128i shuf = _mm_setr_epi8(0, 1, 2, -1, 3, 4, 5, -1, 6, 7, 8, -1, 9, 10, 11, -1);
    const __m128i alpha = _mm_set1_epi32(static_cast<int>(0xFF000000u));
    usize i = 0u;
    for (; i + 10u <= pixel_count; i += 8u) {
        const __m128i in0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i * 3u));
        const __m128i in1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + (i + 4u) * 3u));
        const __m128i out0 = _mm_or_si128(_mm_shuffle_epi8(in0, shuf), alpha);
        const __m128i out1 = _mm_or_si128(_mm_shuffle_epi8(in1, shuf), alpha);
        const __m256i combined = _mm256_inserti128_si256(_mm256_castsi128_si256(out0), out1, 1);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i * 4u), combined);
    }
    UnpackRgb24ToRgba8Scalar(src + i * 3u, dst + i * 4u, pixel_count - i);
}
#endif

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
        vst4q_u8(dst + i * 4u, rgba);
    }
    UnpackRgb24ToRgba8Scalar(src + i * 3u, dst + i * 4u, pixel_count - i);
}
#endif

#if ENGINE_PIXEL_SIMD_WASM
void UnpackRgb24ToRgba8Wasm(const u8* ENGINE_PIXEL_RESTRICT src, u8* ENGINE_PIXEL_RESTRICT dst,
                            usize pixel_count) noexcept {
    const v128_t alpha = wasm_u32x4_splat(0xFF000000u);
    usize i = 0u;
    for (; i + 6u <= pixel_count; i += 4u) {
        const v128_t in = wasm_v128_load(src + i * 3u);
        const v128_t shuffled = wasm_i8x16_shuffle(in, alpha, 0, 1, 2, 19, 3, 4, 5, 19, 6, 7, 8, 19, 9, 10, 11, 19);
        wasm_v128_store(dst + i * 4u, shuffled);
    }
    UnpackRgb24ToRgba8Scalar(src + i * 3u, dst + i * 4u, pixel_count - i);
}
#endif

PixelDispatch SelectPixelUnpack() noexcept {
#if ENGINE_PIXEL_SIMD_X86_ATTR
    const CpuCapabilities& caps = CpuFeatures();
    if (caps.has_avx2) return {&UnpackRgb24ToRgba8Avx2, "CPU/AVX2"};
    if (caps.has_ssse3) return {&UnpackRgb24ToRgba8Ssse3, "CPU/SSSE3"};
#elif ENGINE_PIXEL_SIMD_NEON
    return {&UnpackRgb24ToRgba8Neon, "CPU/NEON"};
#elif ENGINE_PIXEL_SIMD_WASM
    return {&UnpackRgb24ToRgba8Wasm, "WASM/SIMD128"};
#endif
    return {&UnpackRgb24ToRgba8Scalar, "Portable"};
}

const PixelDispatch& ActivePixelUnpack() noexcept {
    static const PixelDispatch k_dispatch = SelectPixelUnpack();
    return k_dispatch;
}

} // namespace

void UnpackRgb24ToRgba8(const u8* src_rgb24, u8* dst_rgba8, usize pixel_count) noexcept {
    if (src_rgb24 == nullptr || dst_rgba8 == nullptr || pixel_count == 0u) return;
    ActivePixelUnpack().fn(src_rgb24, dst_rgba8, pixel_count);
}

cstr PixelSimdTargetName() noexcept {
    return ActivePixelUnpack().name;
}

} // namespace core
