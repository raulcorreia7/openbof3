#include <engine/client/audio.hpp>

#include <algorithm>

#if defined(ENGINE_HAS_HWY)

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

#undef HWY_TARGET_INCLUDE
#define HWY_TARGET_INCLUDE "audio_simd.cpp"
#include <hwy/foreach_target.h>
#include <hwy/highway.h>

HWY_BEFORE_NAMESPACE();
namespace engine::client::HWY_NAMESPACE {

namespace hn = hwy::HWY_NAMESPACE;

void MixAddStereoImpl(engine::types::f32* dst, const engine::types::f32* src, engine::types::usize frame_count,
                      engine::types::f32 gain_l, engine::types::f32 gain_r) {
    const engine::types::usize total_samples = frame_count * 2u;
    const hn::ScalableTag<engine::types::f32> d;
    const engine::types::usize lanes = hn::Lanes(d);
    if (lanes >= 2u && (lanes % 2u) == 0u && total_samples >= lanes) {
        alignas(64) engine::types::f32 gain_pattern[64];
        const engine::types::usize pat_len = std::min(lanes, engine::types::usize{64});
        for (engine::types::usize k = 0; k < pat_len; k += 2u) {
            gain_pattern[k] = gain_l;
            gain_pattern[k + 1u] = gain_r;
        }
        const auto v_gain = hn::Load(d, gain_pattern);
        engine::types::usize i = 0;
        for (; i + lanes <= total_samples; i += lanes) {
            const auto v_dst = hn::LoadU(d, dst + i);
            const auto v_src = hn::LoadU(d, src + i);
            hn::StoreU(hn::MulAdd(v_src, v_gain, v_dst), d, dst + i);
        }
        for (; i + 1u < total_samples; i += 2u) {
            dst[i] += src[i] * gain_l;
            dst[i + 1u] += src[i + 1u] * gain_r;
        }
        return;
    }
    for (engine::types::usize i = 0; i + 1u < total_samples; i += 2u) {
        dst[i] += src[i] * gain_l;
        dst[i + 1u] += src[i + 1u] * gain_r;
    }
}

const char* TargetNameImpl() {
    return hwy::TargetName(HWY_TARGET);
}

} // namespace engine::client::HWY_NAMESPACE
HWY_AFTER_NAMESPACE();

#if HWY_ONCE
namespace engine::client {

HWY_EXPORT(MixAddStereoImpl);
HWY_EXPORT(TargetNameImpl);

void mix_add_stereo_simd(f32* dst, const f32* src, usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    HWY_DYNAMIC_DISPATCH(MixAddStereoImpl)(dst, src, frame_count, gain_l, gain_r);
}

const char* audio_simd_target_name() noexcept {
    return HWY_DYNAMIC_DISPATCH(TargetNameImpl)();
}

} // namespace engine::client
#endif // HWY_ONCE

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#else

namespace engine::client {

void mix_add_stereo_simd(f32* dst, const f32* src, usize frame_count, f32 gain_l, f32 gain_r) noexcept {
    const usize total_samples = frame_count * 2u;
    for (usize i = 0; i + 1u < total_samples; i += 2u) {
        dst[i] += src[i] * gain_l;
        dst[i + 1u] += src[i + 1u] * gain_r;
    }
}

const char* audio_simd_target_name() noexcept {
    return "Scalar";
}

} // namespace engine::client

#endif
