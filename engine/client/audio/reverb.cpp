#include "internal.hpp"

#include <algorithm>

#if (defined(__x86_64__) || defined(__SSE2__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define CLIENT_REVERB_SIMD_SSE2 1
#elif defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <immintrin.h>
  #define CLIENT_REVERB_SIMD_SSE2 1
#else
  #define CLIENT_REVERB_SIMD_SSE2 0
#endif

#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define CLIENT_REVERB_SIMD_NEON 1
#else
  #define CLIENT_REVERB_SIMD_NEON 0
#endif

#if defined(__GNUC__) || defined(__clang__)
  #define ENGINE_RESTRICT __restrict__
#elif defined(_MSC_VER)
  #define ENGINE_RESTRICT __restrict
#else
  #define ENGINE_RESTRICT
#endif

namespace client {

using namespace core;

namespace {

constexpr f32 kReverbWetMax = 0.35f;
constexpr f32 kReverbFeedback = 0.55f;
constexpr f32 kReverbDamp = 0.30f;
constexpr f32 kReverbOneMinusDamp = 1.0f - kReverbDamp;
constexpr f32 kReverbDenormEps = 1e-15f;
constexpr usize kReverbDelayL = 557u;
constexpr usize kReverbDelayR = 677u;
// Flushing LP state every 32 frames keeps decaying normal signals > 1e-32f (well above FLT_MIN ~1.17e-38f)
// while removing the denormal compare from the inner recurrence critical path.
constexpr usize kReverbDenormSubChunk = 32u;

struct CombChunkDesc {
    f32* ENGINE_RESTRICT out = nullptr;
    const f32* ENGINE_RESTRICT read_l = nullptr;
    const f32* ENGINE_RESTRICT read_r = nullptr;
    f32* ENGINE_RESTRICT write_l = nullptr;
    f32* ENGINE_RESTRICT write_r = nullptr;
    usize frames = 0u;
    u32 channels = 2u;
    f32 dry_feed = 1.0f;
    f32 wet_target = 0.0f;
    f32 wet_step = 0.0f;
};

struct CombState {
    f32 wet = 0.0f;
    f32 lp_l = 0.0f;
    f32 lp_r = 0.0f;
};

f32 StepWetRt(f32 wet, f32 wet_target, f32 wet_step) noexcept {
    if (wet < wet_target) return std::min(wet_target, wet + wet_step);
    if (wet > wet_target) return std::max(wet_target, wet - wet_step);
    return wet;
}

f32 FlushReverbDenormRt(f32 lp) noexcept {
    return NearZero(lp, kReverbDenormEps) ? 0.0f : lp;
}

#if CLIENT_REVERB_SIMD_SSE2
template <bool Ramping> void MixReverbStereoChunkRt(const CombChunkDesc& d, CombState& st) noexcept {
    const __m128 v_one_minus_damp = _mm_set1_ps(kReverbOneMinusDamp);
    const __m128 v_damp = _mm_set1_ps(kReverbDamp);
    const __m128 v_dry_feed = _mm_set1_ps(d.dry_feed);
    const __m128 v_feedback = _mm_set1_ps(kReverbFeedback);
    const __m128 v_eps = _mm_set1_ps(kReverbDenormEps);
    const __m128 v_neg_eps = _mm_set1_ps(-kReverbDenormEps);

    f32 cur_wet = st.wet;
    __m128 v_wet = _mm_set1_ps(cur_wet);
    __m128 v_lp = _mm_set_ps(0.0f, 0.0f, st.lp_r, st.lp_l);

    usize offset = 0u;
    while (offset < d.frames) {
        if constexpr (Ramping) {
            if (cur_wet == d.wet_target) break;
        }
        const usize end = std::min(d.frames, offset + kReverbDenormSubChunk);
        for (usize i = offset; i < end; ++i) {
            if constexpr (Ramping) {
                cur_wet = StepWetRt(cur_wet, d.wet_target, d.wet_step);
                v_wet = _mm_set1_ps(cur_wet);
            }
            const __m128 delayed = _mm_unpacklo_ps(_mm_load_ss(d.read_l + i), _mm_load_ss(d.read_r + i));
            v_lp = _mm_add_ps(_mm_mul_ps(delayed, v_one_minus_damp), _mm_mul_ps(v_lp, v_damp));
            const __m128 dry = _mm_castpd_ps(_mm_load_sd(reinterpret_cast<const double*>(d.out + i * 2u)));
            const __m128 wr = _mm_add_ps(_mm_mul_ps(dry, v_dry_feed), _mm_mul_ps(v_lp, v_feedback));
            _mm_store_ss(d.write_l + i, wr);
            _mm_store_ss(d.write_r + i, _mm_shuffle_ps(wr, wr, _MM_SHUFFLE(1, 1, 1, 1)));
            const __m128 mixed = _mm_add_ps(dry, _mm_mul_ps(delayed, v_wet));
            _mm_store_sd(reinterpret_cast<double*>(d.out + i * 2u), _mm_castps_pd(mixed));
        }
        const __m128 quiet = _mm_and_ps(_mm_cmpge_ps(v_lp, v_neg_eps), _mm_cmple_ps(v_lp, v_eps));
        v_lp = _mm_andnot_ps(quiet, v_lp);
        offset = end;
    }
    st.wet = cur_wet;
    st.lp_l = _mm_cvtss_f32(v_lp);
    st.lp_r = _mm_cvtss_f32(_mm_shuffle_ps(v_lp, v_lp, _MM_SHUFFLE(1, 1, 1, 1)));
    if constexpr (Ramping) {
        if (offset < d.frames) {
            CombChunkDesc tail = d;
            tail.out += offset * 2u;
            tail.read_l += offset;
            tail.read_r += offset;
            tail.write_l += offset;
            tail.write_r += offset;
            tail.frames -= offset;
            MixReverbStereoChunkRt<false>(tail, st);
        }
    }
}
#elif CLIENT_REVERB_SIMD_NEON
template <bool Ramping> void MixReverbStereoChunkRt(const CombChunkDesc& d, CombState& st) noexcept {
    const float32x2_t v_one_minus_damp = vdup_n_f32(kReverbOneMinusDamp);
    const float32x2_t v_damp = vdup_n_f32(kReverbDamp);
    const float32x2_t v_dry_feed = vdup_n_f32(d.dry_feed);
    const float32x2_t v_feedback = vdup_n_f32(kReverbFeedback);

    f32 cur_wet = st.wet;
    float32x2_t v_wet = vdup_n_f32(cur_wet);
    const f32 init_lp[2] = {st.lp_l, st.lp_r};
    float32x2_t v_lp = vld1_f32(init_lp);

    usize offset = 0u;
    while (offset < d.frames) {
        if constexpr (Ramping) {
            if (cur_wet == d.wet_target) break;
        }
        const usize end = std::min(d.frames, offset + kReverbDenormSubChunk);
        for (usize i = offset; i < end; ++i) {
            if constexpr (Ramping) {
                cur_wet = StepWetRt(cur_wet, d.wet_target, d.wet_step);
                v_wet = vdup_n_f32(cur_wet);
            }
            const f32 del_arr[2] = {d.read_l[i], d.read_r[i]};
            const float32x2_t delayed = vld1_f32(del_arr);
            v_lp = vadd_f32(vmul_f32(delayed, v_one_minus_damp), vmul_f32(v_lp, v_damp));
            const float32x2_t dry = vld1_f32(d.out + i * 2u);
            const float32x2_t wr = vadd_f32(vmul_f32(dry, v_dry_feed), vmul_f32(v_lp, v_feedback));
            d.write_l[i] = vget_lane_f32(wr, 0);
            d.write_r[i] = vget_lane_f32(wr, 1);
            vst1_f32(d.out + i * 2u, vadd_f32(dry, vmul_f32(delayed, v_wet)));
        }
        const f32 fl[2] = {FlushReverbDenormRt(vget_lane_f32(v_lp, 0)), FlushReverbDenormRt(vget_lane_f32(v_lp, 1))};
        v_lp = vld1_f32(fl);
        offset = end;
    }
    st.wet = cur_wet;
    st.lp_l = vget_lane_f32(v_lp, 0);
    st.lp_r = vget_lane_f32(v_lp, 1);
    if constexpr (Ramping) {
        if (offset < d.frames) {
            CombChunkDesc tail = d;
            tail.out += offset * 2u;
            tail.read_l += offset;
            tail.read_r += offset;
            tail.write_l += offset;
            tail.write_r += offset;
            tail.frames -= offset;
            MixReverbStereoChunkRt<false>(tail, st);
        }
    }
}
#else
template <bool Ramping> void MixReverbStereoChunkRt(const CombChunkDesc& d, CombState& st) noexcept {
    f32 cur_wet = st.wet;
    f32 cur_lp_l = st.lp_l;
    f32 cur_lp_r = st.lp_r;
    usize offset = 0u;
    while (offset < d.frames) {
        if constexpr (Ramping) {
            if (cur_wet == d.wet_target) break;
        }
        const usize end = std::min(d.frames, offset + kReverbDenormSubChunk);
        for (usize i = offset; i < end; ++i) {
            if constexpr (Ramping) cur_wet = StepWetRt(cur_wet, d.wet_target, d.wet_step);
            const f32 delayed_l = d.read_l[i];
            const f32 delayed_r = d.read_r[i];
            cur_lp_l = delayed_l * kReverbOneMinusDamp + cur_lp_l * kReverbDamp;
            cur_lp_r = delayed_r * kReverbOneMinusDamp + cur_lp_r * kReverbDamp;
            const f32 dry_l = d.out[i * 2u];
            const f32 dry_r = d.out[i * 2u + 1u];
            d.write_l[i] = dry_l * d.dry_feed + cur_lp_l * kReverbFeedback;
            d.write_r[i] = dry_r * d.dry_feed + cur_lp_r * kReverbFeedback;
            d.out[i * 2u] = dry_l + delayed_l * cur_wet;
            d.out[i * 2u + 1u] = dry_r + delayed_r * cur_wet;
        }
        cur_lp_l = FlushReverbDenormRt(cur_lp_l);
        cur_lp_r = FlushReverbDenormRt(cur_lp_r);
        offset = end;
    }
    st.wet = cur_wet;
    st.lp_l = cur_lp_l;
    st.lp_r = cur_lp_r;
    if constexpr (Ramping) {
        if (offset < d.frames) {
            CombChunkDesc tail = d;
            tail.out += offset * 2u;
            tail.read_l += offset;
            tail.read_r += offset;
            tail.write_l += offset;
            tail.write_r += offset;
            tail.frames -= offset;
            MixReverbStereoChunkRt<false>(tail, st);
        }
    }
}
#endif

void MixReverbGenericChunkRt(const CombChunkDesc& d, CombState& st) noexcept {
    f32 cur_wet = st.wet;
    f32 cur_lp_l = st.lp_l;
    f32 cur_lp_r = st.lp_r;
    usize offset = 0u;
    while (offset < d.frames) {
        const usize end = std::min(d.frames, offset + kReverbDenormSubChunk);
        const bool steady = (cur_wet == d.wet_target);
        for (usize i = offset; i < end; ++i) {
            if (!steady) cur_wet = StepWetRt(cur_wet, d.wet_target, d.wet_step);
            const f32 delayed_l = d.read_l[i];
            const f32 delayed_r = d.read_r[i];
            cur_lp_l = delayed_l * kReverbOneMinusDamp + cur_lp_l * kReverbDamp;
            cur_lp_r = delayed_r * kReverbOneMinusDamp + cur_lp_r * kReverbDamp;
            const usize off = i * d.channels;
            const f32 dry = d.out[off] * d.dry_feed;
            d.write_l[i] = dry + cur_lp_l * kReverbFeedback;
            d.write_r[i] = dry + cur_lp_r * kReverbFeedback;
            const f32 wet_mono = 0.5f * (delayed_l + delayed_r) * cur_wet;
            for (u32 c = 0; c < d.channels; ++c) d.out[off + c] += wet_mono;
        }
        cur_lp_l = FlushReverbDenormRt(cur_lp_l);
        cur_lp_r = FlushReverbDenormRt(cur_lp_r);
        offset = end;
    }
    st.wet = cur_wet;
    st.lp_l = cur_lp_l;
    st.lp_r = cur_lp_r;
}

void DispatchCombChunkRt(const CombChunkDesc& d, CombState& st) noexcept {
    if (d.channels != 2u) {
        MixReverbGenericChunkRt(d, st);
        return;
    }
    if (st.wet == d.wet_target) {
        MixReverbStereoChunkRt<false>(d, st);
    } else {
        MixReverbStereoChunkRt<true>(d, st);
    }
}

} // namespace

void SoundWorld::ApplyReverbRt(f32* out_interleaved, u32 frames, u32 channels) noexcept {
    // Stereo damped feedback comb delay lines with mutually prime taps (~11.6 ms L, ~14.1 ms R at 48 kHz).
    constexpr usize kMask = kReverbDelayFrames - 1u;
    static_assert((kReverbDelayFrames & kMask) == 0u && kReverbDelayL < kReverbDelayFrames &&
                  kReverbDelayR < kReverbDelayFrames);

    const bool enabled = m_reverb_enabled.load(std::memory_order_acquire);
    if (!enabled && !m_reverb.active) return;
    if (enabled) m_reverb.active = true;

    const f32 ramp_frames = std::max(1.0f, static_cast<f32>(m_sample_rate) * 0.01f);
    const f32 wet_step = kReverbWetMax / ramp_frames;
    const f32 wet_target = enabled ? kReverbWetMax : 0.0f;
    const f32 dry_feed = enabled ? 1.0f : 0.0f;

    f32* delay_l = m_reverb.delay_l.data();
    f32* delay_r = m_reverb.delay_r.data();
    usize cursor = m_reverb.cursor;
    CombState st{m_reverb.wet, m_reverb.lp_l, m_reverb.lp_r};
    usize remaining = frames;
    f32* out = out_interleaved;

    while (remaining > 0u) {
        const usize read_l = (cursor + kReverbDelayFrames - kReverbDelayL) & kMask;
        const usize read_r = (cursor + kReverbDelayFrames - kReverbDelayR) & kMask;
        // Capping chunk at kReverbDelayL guarantees disjoint read/write spans with zero modulo indexing.
        const usize chunk = std::min({remaining, kReverbDelayL, kReverbDelayFrames - cursor,
                                      kReverbDelayFrames - read_l, kReverbDelayFrames - read_r});
        const CombChunkDesc desc{
            .out = out,
            .read_l = delay_l + read_l,
            .read_r = delay_r + read_r,
            .write_l = delay_l + cursor,
            .write_r = delay_r + cursor,
            .frames = chunk,
            .channels = channels,
            .dry_feed = dry_feed,
            .wet_target = wet_target,
            .wet_step = wet_step,
        };
        DispatchCombChunkRt(desc, st);
        cursor = (cursor + chunk) & kMask;
        out += chunk * channels;
        remaining -= chunk;
    }

    m_reverb.cursor = cursor;
    m_reverb.lp_l = st.lp_l;
    m_reverb.lp_r = st.lp_r;
    m_reverb.wet = st.wet;

    if (!enabled && st.wet <= 0.0f) {
        m_reverb.delay_l.fill(0.0f);
        m_reverb.delay_r.fill(0.0f);
        m_reverb.lp_l = 0.0f;
        m_reverb.lp_r = 0.0f;
        m_reverb.cursor = 0u;
        m_reverb.wet = 0.0f;
        m_reverb.active = false;
    }
}

} // namespace client
