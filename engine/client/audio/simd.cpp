#include <engine/client/audio/audio.hpp>
#include <engine/core/hardware_caps.hpp>

#include <bit>
#include <cmath>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define ENGINE_AUDIO_SIMD_X86_ATTR 1
#else
  #define ENGINE_AUDIO_SIMD_X86_ATTR 0
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <immintrin.h>
  #define ENGINE_AUDIO_SIMD_MSVC_X86 1
#else
  #define ENGINE_AUDIO_SIMD_MSVC_X86 0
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

constexpr usize kSseLanes = 4u;
constexpr usize kAvxLanes = 8u;
constexpr u32 kEvenPairMask = 0x3u;
constexpr u32 kOddPairMask = 0xCu;

using MixStereoFn = void (*)(f32*, const f32*, usize, f32, f32) noexcept;
using MixMonoFn = void (*)(f32*, const f32*, usize, f32, f32) noexcept;
using ScaleFn = void (*)(f32*, usize, f32) noexcept;
using DownmixFn = void (*)(f32*, usize, f32) noexcept;
using CountAudibleFn = u32 (*)(const f32*, usize, f32) noexcept;

struct AudioSimdDispatch {
    MixStereoFn mix_stereo;
    MixMonoFn mix_mono;
    ScaleFn scale;
    DownmixFn downmix;
    CountAudibleFn count_audible;
    const char* name;
};

void MixAddStereoScalar(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                        f32 gain_r) noexcept {
    for (usize f = 0; f < frame_count; ++f) {
        dst[f * 2u] += src[f * 2u] * gain_l;
        dst[f * 2u + 1u] += src[f * 2u + 1u] * gain_r;
    }
}

void MixAddMonoToStereoScalar(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src_mono, usize frame_count,
                              f32 gain_l, f32 gain_r) noexcept {
    for (usize f = 0; f < frame_count; ++f) {
        const f32 s = src_mono[f];
        dst[f * 2u] += s * gain_l;
        dst[f * 2u + 1u] += s * gain_r;
    }
}

void ScaleBufferScalar(f32* ENGINE_RESTRICT buf, usize sample_count, f32 gain) noexcept {
    for (usize i = 0; i < sample_count; ++i) buf[i] *= gain;
}

void DownmixStereoToMonoScalar(f32* ENGINE_RESTRICT interleaved, usize frame_count, f32 master_gain) noexcept {
    const f32 half_gain = 0.5f * master_gain;
    for (usize f = 0; f < frame_count; ++f) {
        const f32 mid = (interleaved[f * 2u] + interleaved[f * 2u + 1u]) * half_gain;
        interleaved[f * 2u] = mid;
        interleaved[f * 2u + 1u] = mid;
    }
}

u32 CountAudibleFramesStereoScalar(const f32* interleaved, usize frame_count, f32 eps) noexcept {
    u32 audible = 0u;
    for (usize f = 0; f < frame_count; ++f) {
        const f32 l = interleaved[f * 2u];
        const f32 r = interleaved[f * 2u + 1u];
        const bool l_nz = (l < -eps || l > eps);
        const bool r_nz = (r < -eps || r > eps);
        if (l_nz || r_nz) ++audible;
    }
    return audible;
}

#if ENGINE_AUDIO_SIMD_X86_ATTR || ENGINE_AUDIO_SIMD_MSVC_X86

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void MixAddStereoSse2(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                      f32 gain_r) noexcept {
    const __m128 gains = _mm_set_ps(gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        _mm_storeu_ps(dst + idx, _mm_add_ps(_mm_loadu_ps(dst + idx), _mm_mul_ps(_mm_loadu_ps(src + idx), gains)));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void MixAddMonoToStereoSse2(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src_mono, usize frame_count,
                            f32 gain_l, f32 gain_r) noexcept {
    const __m128 gains = _mm_set_ps(gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + kSseLanes <= frame_count; f += kSseLanes) {
        const __m128 m = _mm_loadu_ps(src_mono + f);
        const __m128 m01 = _mm_unpacklo_ps(m, m);
        const __m128 m23 = _mm_unpackhi_ps(m, m);
        const usize idx = f * 2u;
        _mm_storeu_ps(dst + idx, _mm_add_ps(_mm_loadu_ps(dst + idx), _mm_mul_ps(m01, gains)));
        _mm_storeu_ps(dst + idx + kSseLanes, _mm_add_ps(_mm_loadu_ps(dst + idx + kSseLanes), _mm_mul_ps(m23, gains)));
    }
    MixAddMonoToStereoScalar(dst + f * 2u, src_mono + f, frame_count - f, gain_l, gain_r);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void ScaleBufferSse2(f32* ENGINE_RESTRICT buf, usize sample_count, f32 gain) noexcept {
    const __m128 vg = _mm_set1_ps(gain);
    usize i = 0;
    for (; i + kSseLanes <= sample_count; i += kSseLanes) {
        _mm_storeu_ps(buf + i, _mm_mul_ps(_mm_loadu_ps(buf + i), vg));
    }
    ScaleBufferScalar(buf + i, sample_count - i, gain);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void DownmixStereoToMonoSse2(f32* ENGINE_RESTRICT interleaved, usize frame_count, f32 master_gain) noexcept {
    const __m128 half_g = _mm_set1_ps(0.5f * master_gain);
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        const __m128 v = _mm_loadu_ps(interleaved + idx);
        const __m128 swapped = _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 3, 0, 1));
        _mm_storeu_ps(interleaved + idx, _mm_mul_ps(_mm_add_ps(v, swapped), half_g));
    }
    DownmixStereoToMonoScalar(interleaved + f * 2u, frame_count - f, master_gain);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
u32 CountAudibleFramesStereoSse2(const f32* interleaved, usize frame_count, f32 eps) noexcept {
    const __m128 v_pos = _mm_set1_ps(eps);
    const __m128 v_neg = _mm_set1_ps(-eps);
    u32 audible = 0u;
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const __m128 v = _mm_loadu_ps(interleaved + f * 2u);
        const __m128 quiet = _mm_and_ps(_mm_cmpge_ps(v, v_neg), _mm_cmple_ps(v, v_pos));
        const u32 loud_mask = static_cast<u32>(~_mm_movemask_ps(quiet)) & 0xFu;
        audible += ((loud_mask & kEvenPairMask) != 0u ? 1u : 0u) + ((loud_mask & kOddPairMask) != 0u ? 1u : 0u);
    }
    return audible + CountAudibleFramesStereoScalar(interleaved + f * 2u, frame_count - f, eps);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void MixAddStereoAvx2(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                      f32 gain_r) noexcept {
    const __m256 gains = _mm256_set_ps(gain_r, gain_l, gain_r, gain_l, gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + kSseLanes <= frame_count; f += kSseLanes) {
        const usize idx = f * 2u;
        _mm256_storeu_ps(dst + idx,
                         _mm256_add_ps(_mm256_loadu_ps(dst + idx), _mm256_mul_ps(_mm256_loadu_ps(src + idx), gains)));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("avx2,fma")))
  #endif
void MixAddStereoAvx2Fma(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                         f32 gain_r) noexcept {
    const __m256 gains = _mm256_set_ps(gain_r, gain_l, gain_r, gain_l, gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + kSseLanes <= frame_count; f += kSseLanes) {
        const usize idx = f * 2u;
        _mm256_storeu_ps(dst + idx, _mm256_fmadd_ps(_mm256_loadu_ps(src + idx), gains, _mm256_loadu_ps(dst + idx)));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("avx2,fma")))
  #endif
void MixAddMonoToStereoAvx2Fma(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src_mono, usize frame_count,
                               f32 gain_l, f32 gain_r) noexcept {
    const __m256 gains = _mm256_set_ps(gain_r, gain_l, gain_r, gain_l, gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + kSseLanes <= frame_count; f += kSseLanes) {
        const __m128 m = _mm_loadu_ps(src_mono + f);
        const __m256 m_dup =
            _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_unpacklo_ps(m, m)), _mm_unpackhi_ps(m, m), 1);
        const usize idx = f * 2u;
        _mm256_storeu_ps(dst + idx, _mm256_fmadd_ps(m_dup, gains, _mm256_loadu_ps(dst + idx)));
    }
    MixAddMonoToStereoScalar(dst + f * 2u, src_mono + f, frame_count - f, gain_l, gain_r);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void ScaleBufferAvx2(f32* ENGINE_RESTRICT buf, usize sample_count, f32 gain) noexcept {
    const __m256 vg = _mm256_set1_ps(gain);
    usize i = 0;
    for (; i + kAvxLanes <= sample_count; i += kAvxLanes) {
        _mm256_storeu_ps(buf + i, _mm256_mul_ps(_mm256_loadu_ps(buf + i), vg));
    }
    ScaleBufferScalar(buf + i, sample_count - i, gain);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void DownmixStereoToMonoAvx2(f32* ENGINE_RESTRICT interleaved, usize frame_count, f32 master_gain) noexcept {
    const __m256 half_g = _mm256_set1_ps(0.5f * master_gain);
    usize f = 0;
    for (; f + kSseLanes <= frame_count; f += kSseLanes) {
        const usize idx = f * 2u;
        const __m256 v = _mm256_loadu_ps(interleaved + idx);
        const __m256 swapped = _mm256_permute_ps(v, _MM_SHUFFLE(2, 3, 0, 1));
        _mm256_storeu_ps(interleaved + idx, _mm256_mul_ps(_mm256_add_ps(v, swapped), half_g));
    }
    DownmixStereoToMonoScalar(interleaved + f * 2u, frame_count - f, master_gain);
}

  #if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
u32 CountAudibleFramesStereoAvx2(const f32* interleaved, usize frame_count, f32 eps) noexcept {
    const __m256 v_pos = _mm256_set1_ps(eps);
    const __m256 v_neg = _mm256_set1_ps(-eps);
    u32 audible = 0u;
    usize f = 0;
    for (; f + kSseLanes <= frame_count; f += kSseLanes) {
        const __m256 v = _mm256_loadu_ps(interleaved + f * 2u);
        const __m256 quiet = _mm256_and_ps(_mm256_cmp_ps(v, v_neg, _CMP_GE_OQ), _mm256_cmp_ps(v, v_pos, _CMP_LE_OQ));
        const u32 loud = static_cast<u32>(~_mm256_movemask_ps(quiet)) & 0xFFu;
        const u32 paired = (loud | (loud >> 1u)) & 0x55u;
        audible += static_cast<u32>(std::popcount(paired));
    }
    return audible + CountAudibleFramesStereoScalar(interleaved + f * 2u, frame_count - f, eps);
}

#endif // ENGINE_AUDIO_SIMD_X86_ATTR || ENGINE_AUDIO_SIMD_MSVC_X86

#if ENGINE_AUDIO_SIMD_NEON
void MixAddStereoNeon(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                      f32 gain_r) noexcept {
    const f32 gain_arr[4] = {gain_l, gain_r, gain_l, gain_r};
    const float32x4_t gains = vld1q_f32(gain_arr);
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        vst1q_f32(dst + idx, vmlaq_f32(vld1q_f32(dst + idx), vld1q_f32(src + idx), gains));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}

void ScaleBufferNeon(f32* ENGINE_RESTRICT buf, usize sample_count, f32 gain) noexcept {
    const float32x4_t vg = vdupq_n_f32(gain);
    usize i = 0;
    for (; i + kSseLanes <= sample_count; i += kSseLanes) vst1q_f32(buf + i, vmulq_f32(vld1q_f32(buf + i), vg));
    ScaleBufferScalar(buf + i, sample_count - i, gain);
}
#endif

#if ENGINE_AUDIO_SIMD_WASM
void MixAddStereoWasmSimd(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                          f32 gain_r) noexcept {
    const v128_t gains = wasm_f32x4_make(gain_l, gain_r, gain_l, gain_r);
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        wasm_v128_store(dst + idx,
                        wasm_f32x4_add(wasm_v128_load(dst + idx), wasm_f32x4_mul(wasm_v128_load(src + idx), gains)));
    }
    MixAddStereoScalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}

void ScaleBufferWasmSimd(f32* ENGINE_RESTRICT buf, usize sample_count, f32 gain) noexcept {
    const v128_t vg = wasm_f32x4_splat(gain);
    usize i = 0;
    for (; i + kSseLanes <= sample_count; i += kSseLanes)
        wasm_v128_store(buf + i, wasm_f32x4_mul(wasm_v128_load(buf + i), vg));
    ScaleBufferScalar(buf + i, sample_count - i, gain);
}
#endif

AudioSimdDispatch SelectAudioSimd() noexcept {
    AudioSimdDispatch d{
        &MixAddStereoScalar,        &MixAddMonoToStereoScalar,       &ScaleBufferScalar,
        &DownmixStereoToMonoScalar, &CountAudibleFramesStereoScalar, "Portable",
    };
#if ENGINE_AUDIO_SIMD_X86_ATTR || ENGINE_AUDIO_SIMD_MSVC_X86
    const core::CpuCapabilities& caps = core::CpuFeatures();
    if (caps.has_avx2 && caps.has_fma) {
        return {&MixAddStereoAvx2Fma,     &MixAddMonoToStereoAvx2Fma,    &ScaleBufferAvx2,
                &DownmixStereoToMonoAvx2, &CountAudibleFramesStereoAvx2, "CPU/AVX2+FMA"};
    }
    if (caps.has_avx2) {
        return {&MixAddStereoAvx2,        &MixAddMonoToStereoSse2,       &ScaleBufferAvx2,
                &DownmixStereoToMonoAvx2, &CountAudibleFramesStereoAvx2, "CPU/AVX2"};
    }
    if (caps.has_sse2) {
        return {&MixAddStereoSse2,        &MixAddMonoToStereoSse2,       &ScaleBufferSse2,
                &DownmixStereoToMonoSse2, &CountAudibleFramesStereoSse2, "CPU/SSE2"};
    }
#elif ENGINE_AUDIO_SIMD_NEON
    d.mix_stereo = &MixAddStereoNeon;
    d.scale = &ScaleBufferNeon;
    d.name = "CPU/NEON";
#elif ENGINE_AUDIO_SIMD_WASM
    d.mix_stereo = &MixAddStereoWasmSimd;
    d.scale = &ScaleBufferWasmSimd;
    d.name = "WASM/SIMD128";
#endif
    return d;
}

const AudioSimdDispatch& ActiveAudioSimd() noexcept {
    static const AudioSimdDispatch k_dispatch = SelectAudioSimd();
    return k_dispatch;
}

} // namespace

void MixAddStereoSimd(f32* dst, const f32* src, usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    if (dst == nullptr || src == nullptr || frame_count == 0u) return;
    ActiveAudioSimd().mix_stereo(dst, src, frame_count, gain_l, gain_r);
}

void MixAddMonoToStereoSimd(f32* dst_interleaved, const f32* src_mono, usize frame_count, f32 gain_l,
                            f32 gain_r) noexcept {
    if (dst_interleaved == nullptr || src_mono == nullptr || frame_count == 0u) return;
    ActiveAudioSimd().mix_mono(dst_interleaved, src_mono, frame_count, gain_l, gain_r);
}

void ScaleBufferSimd(f32* buf, usize sample_count, f32 gain) noexcept {
    if (buf == nullptr || sample_count == 0u) return;
    ActiveAudioSimd().scale(buf, sample_count, gain);
}

void DownmixStereoToMonoSimd(f32* interleaved, usize frame_count, f32 master_gain) noexcept {
    if (interleaved == nullptr || frame_count == 0u) return;
    ActiveAudioSimd().downmix(interleaved, frame_count, master_gain);
}

u32 CountAudibleFramesStereoSimd(const f32* interleaved, usize frame_count, f32 eps) noexcept {
    if (interleaved == nullptr || frame_count == 0u) return 0u;
    return ActiveAudioSimd().count_audible(interleaved, frame_count, eps);
}

const char* AudioSimdTargetName() noexcept {
    return ActiveAudioSimd().name;
}

} // namespace client
