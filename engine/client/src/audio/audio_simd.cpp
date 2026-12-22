#include <engine/client/audio.hpp>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL_cpuinfo.h>
#endif

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define ENGINE_AUDIO_SIMD_X86_ATTR 1
#else
  #define ENGINE_AUDIO_SIMD_X86_ATTR 0
#endif

#if defined(__ARM_NEON)
  #include <arm_neon.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
  #define ENGINE_RESTRICT __restrict__
#elif defined(_MSC_VER)
  #define ENGINE_RESTRICT __restrict
#else
  #define ENGINE_RESTRICT
#endif

namespace engine::audio {

namespace {

using MixStereoFn = void (*)(f32*, const f32*, usize, f32, f32) noexcept;

struct MixerDispatch {
    MixStereoFn fn;
    const char* name;
};

void mix_add_stereo_scalar(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                           f32 gain_r) noexcept {
    for (usize f = 0; f < frame_count; ++f) {
        dst[f * 2u] += src[f * 2u] * gain_l;
        dst[f * 2u + 1u] += src[f * 2u + 1u] * gain_r;
    }
}

#if ENGINE_AUDIO_SIMD_X86_ATTR
__attribute__((target("sse2"))) void mix_add_stereo_sse2(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src,
                                                         usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    const __m128 gains = _mm_set_ps(gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        const __m128 s = _mm_loadu_ps(src + idx);
        const __m128 d = _mm_loadu_ps(dst + idx);
        _mm_storeu_ps(dst + idx, _mm_add_ps(d, _mm_mul_ps(s, gains)));
    }
    mix_add_stereo_scalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}

// Keep pure AVX2 without assuming FMA because SDL3 reports SDL_HasAVX2() but not FMA separately.
__attribute__((target("avx2"))) void mix_add_stereo_avx2(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src,
                                                         usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    const __m256 gains = _mm256_set_ps(gain_r, gain_l, gain_r, gain_l, gain_r, gain_l, gain_r, gain_l);
    usize f = 0;
    for (; f + 4u <= frame_count; f += 4u) {
        const usize idx = f * 2u;
        const __m256 s = _mm256_loadu_ps(src + idx);
        const __m256 d = _mm256_loadu_ps(dst + idx);
        _mm256_storeu_ps(dst + idx, _mm256_add_ps(d, _mm256_mul_ps(s, gains)));
    }
    mix_add_stereo_scalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}
#endif

#if defined(__ARM_NEON)
void mix_add_stereo_neon(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                         f32 gain_r) noexcept {
    const float32x4_t gains = {gain_l, gain_r, gain_l, gain_r};
    usize f = 0;
    for (; f + 2u <= frame_count; f += 2u) {
        const usize idx = f * 2u;
        const float32x4_t s = vld1q_f32(src + idx);
        const float32x4_t d = vld1q_f32(dst + idx);
        vst1q_f32(dst + idx, vmlaq_f32(d, s, gains));
    }
    mix_add_stereo_scalar(dst + f * 2u, src + f * 2u, frame_count - f, gain_l, gain_r);
}
#endif

MixerDispatch select_mixer() noexcept {
#if defined(ENGINE_HAS_SDL3)
  #if ENGINE_AUDIO_SIMD_X86_ATTR
    if (SDL_HasAVX2()) {
        return {&mix_add_stereo_avx2, "SDL3/AVX2"};
    }
    if (SDL_HasSSE2()) {
        return {&mix_add_stereo_sse2, "SDL3/SSE2"};
    }
  #elif defined(__ARM_NEON)
    if (SDL_HasNEON()) {
        return {&mix_add_stereo_neon, "SDL3/NEON"};
    }
  #endif
#elif ENGINE_AUDIO_SIMD_X86_ATTR && defined(__SSE2__)
    return {&mix_add_stereo_sse2, "SSE2"};
#elif defined(__ARM_NEON)
    return {&mix_add_stereo_neon, "NEON"};
#endif
    return {&mix_add_stereo_scalar, "Portable"};
}

const MixerDispatch& active_mixer() noexcept {
    static const MixerDispatch kDispatch = select_mixer();
    return kDispatch;
}

} // namespace

void mix_add_stereo_simd(f32* dst, const f32* src, usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    if (dst == nullptr || src == nullptr || frame_count == 0u) return;
    active_mixer().fn(dst, src, frame_count, gain_l, gain_r);
}

const char* audio_simd_target_name() noexcept {
    return active_mixer().name;
}

} // namespace engine::audio
