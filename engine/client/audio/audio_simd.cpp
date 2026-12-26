#include <engine/client/audio.hpp>
#include <engine/core/hardware_caps.hpp>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define ENGINE_AUDIO_SIMD_X86_ATTR 1
#else
  #define ENGINE_AUDIO_SIMD_X86_ATTR 0
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <emmintrin.h>
  #define ENGINE_AUDIO_SIMD_MSVC_SSE2 1
#else
  #define ENGINE_AUDIO_SIMD_MSVC_SSE2 0
#endif

#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define ENGINE_AUDIO_SIMD_NEON 1
#else
  #define ENGINE_AUDIO_SIMD_NEON 0
#endif

#if defined(__wasm_simd128__)
  #include <wasm_simd128.h>
  #define ENGINE_AUDIO_SIMD_WASM 1
#else
  #define ENGINE_AUDIO_SIMD_WASM 0
#endif

#if defined(__GNUC__) || defined(__clang__)
  #define ENGINE_RESTRICT __restrict__
#elif defined(_MSC_VER)
  #define ENGINE_RESTRICT __restrict
#else
  #define ENGINE_RESTRICT
#endif

namespace client {

namespace {

using MixStereoFn = void (*)(f32*, const f32*, usize, f32, f32) noexcept;

struct MixerDispatch {
    MixStereoFn fn;
    const char* name;
};

void MixAddStereoScalar(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                        f32 gain_r) noexcept {
    for (usize f = 0; f < frame_count; ++f) {
        dst[f * 2u] += src[f * 2u] * gain_l;
        dst[f * 2u + 1u] += src[f * 2u + 1u] * gain_r;
    }
}

#if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("sse2"))) void MixAddStereoSse2(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src,
                                                      usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    const __m128 gains = _mm_set_ps(gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        const __m128 s = _mm_loadu_ps(src + idx);
        const __m128 d = _mm_loadu_ps(dst + idx);
        _mm_storeu_ps(dst + idx, _mm_add_ps(d, _mm_mul_ps(s, gains)));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}

__attribute__((target("avx2"))) void MixAddStereoAvx2(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src,
                                                      usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    constexpr usize kAvx2StereoFramesPerIter = 4u;
    const __m256 gains = _mm256_set_ps(gain_r, gain_l, gain_r, gain_l, gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + kAvx2StereoFramesPerIter <= frame_count; f += kAvx2StereoFramesPerIter) {
        const usize idx = f * 2u;
        const __m256 s = _mm256_loadu_ps(src + idx);
        const __m256 d = _mm256_loadu_ps(dst + idx);
        _mm256_storeu_ps(dst + idx, _mm256_add_ps(d, _mm256_mul_ps(s, gains)));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}

__attribute__((target("avx2,fma"))) void MixAddStereoAvx2Fma(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src,
                                                             usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    constexpr usize kAvx2StereoFramesPerIter = 4u;
    const __m256 gains = _mm256_set_ps(gain_r, gain_l, gain_r, gain_l, gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + kAvx2StereoFramesPerIter <= frame_count; f += kAvx2StereoFramesPerIter) {
        const usize idx = f * 2u;
        const __m256 s = _mm256_loadu_ps(src + idx);
        const __m256 d = _mm256_loadu_ps(dst + idx);
        _mm256_storeu_ps(dst + idx, _mm256_fmadd_ps(s, gains, d));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}
#elif ENGINE_AUDIO_SIMD_MSVC_SSE2
void MixAddStereoSse2(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                      f32 gain_r) noexcept {
    const __m128 gains = _mm_set_ps(gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        const __m128 s = _mm_loadu_ps(src + idx);
        const __m128 d = _mm_loadu_ps(dst + idx);
        _mm_storeu_ps(dst + idx, _mm_add_ps(d, _mm_mul_ps(s, gains)));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}
#endif

#if ENGINE_AUDIO_SIMD_NEON
void MixAddStereoNeon(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                      f32 gain_r) noexcept {
    const f32 gain_arr[4] = {gain_l, gain_r, gain_l, gain_r};
    const float32x4_t gains = vld1q_f32(gain_arr);
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        const float32x4_t s = vld1q_f32(src + idx);
        const float32x4_t d = vld1q_f32(dst + idx);
        vst1q_f32(dst + idx, vmlaq_f32(d, s, gains));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}
#endif

#if ENGINE_AUDIO_SIMD_WASM
void MixAddStereoWasmSimd(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                          f32 gain_r) noexcept {
    const v128_t gains = wasm_f32x4_make(gain_l, gain_r, gain_l, gain_r);
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        const v128_t s = wasm_v128_load(src + idx);
        const v128_t d = wasm_v128_load(dst + idx);
        wasm_v128_store(dst + idx, wasm_f32x4_add(d, wasm_f32x4_mul(s, gains)));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}
#endif

MixerDispatch SelectMixer() noexcept {
#if ENGINE_AUDIO_SIMD_X86_ATTR
    const core::CpuCapabilities& caps = core::CpuFeatures();
    if (caps.has_avx2 && caps.has_fma) return {&MixAddStereoAvx2Fma, "CPU/AVX2+FMA"};
    if (caps.has_avx2) return {&MixAddStereoAvx2, "CPU/AVX2"};
    if (caps.has_sse2) return {&MixAddStereoSse2, "CPU/SSE2"};
#elif ENGINE_AUDIO_SIMD_MSVC_SSE2
    return {&MixAddStereoSse2, "CPU/SSE2"};
#elif ENGINE_AUDIO_SIMD_NEON
    return {&MixAddStereoNeon, "CPU/NEON"};
#elif ENGINE_AUDIO_SIMD_WASM
    return {&MixAddStereoWasmSimd, "WASM/SIMD128"};
#endif
    return {&MixAddStereoScalar, "Portable"};
}

const MixerDispatch& ActiveMixer() noexcept {
    static const MixerDispatch k_dispatch = SelectMixer();
    return k_dispatch;
}

} // namespace

void MixAddStereoSimd(f32* dst, const f32* src, usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    if (dst == nullptr || src == nullptr || frame_count == 0u) return;
    ActiveMixer().fn(dst, src, frame_count, gain_l, gain_r);
}

const char* AudioSimdTargetName() noexcept {
    return ActiveMixer().name;
}

} // namespace client
