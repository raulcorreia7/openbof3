#include <engine/client/audio.hpp>

#if defined(__GNUC__) || defined(__clang__)
  #define ENGINE_RESTRICT __restrict__
#elif defined(_MSC_VER)
  #define ENGINE_RESTRICT __restrict
#else
  #define ENGINE_RESTRICT
#endif

namespace engine::audio {

namespace {

void mix_add_stereo_impl(f32* ENGINE_RESTRICT dst, const f32* ENGINE_RESTRICT src, usize frame_count, f32 gain_l,
                         f32 gain_r) noexcept {
    for (usize f = 0; f < frame_count; ++f) {
        dst[f * 2u] += src[f * 2u] * gain_l;
        dst[f * 2u + 1u] += src[f * 2u + 1u] * gain_r;
    }
}

} // namespace

void mix_add_stereo_simd(f32* dst, const f32* src, usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    if (dst == nullptr || src == nullptr || frame_count == 0u) return;
    mix_add_stereo_impl(dst, src, frame_count, gain_l, gain_r);
}

const char* audio_simd_target_name() noexcept {
    return "Portable";
}

} // namespace engine::audio
