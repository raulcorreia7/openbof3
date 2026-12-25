#include "audio_internal.hpp"

#include <algorithm>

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

// 8x8 Hadamard FDN StudioHd reverb constants (8 mutually prime tap lengths at 48 kHz).
constexpr usize kFdnLines = 8u;
constexpr std::array<usize, kFdnLines> kFdnDelays{557u, 677u, 811u, 967u, 1129u, 1307u, 1499u, 1721u};
constexpr f32 kFdnWetMax = 0.32f;
constexpr f32 kFdnFeedback = 0.78f;
constexpr f32 kFdnDamp = 0.28f;
constexpr f32 kFdnOneMinusDamp = 1.0f - kFdnDamp;
constexpr f32 kFdnHadamardScale = 0.35355339059f; // 1 / sqrt(8)
constexpr f32 kFdnOutputScale = 0.25f;
constexpr f32 kFdnInputScale = 0.25f;

// Normalized orthogonal 8x8 Fast Walsh-Hadamard Transform: y = (1/sqrt(8)) * H_8 * x.
void Hadamard8InPlace(std::array<f32, kFdnLines>& v) noexcept {
    constexpr usize kHalfLines = kFdnLines / 2u;
    // Stage 1: stride 1
    for (usize i = 0u; i < kFdnLines; i += 2u) {
        const f32 a = v[i];
        const f32 b = v[i + 1u];
        v[i] = a + b;
        v[i + 1u] = a - b;
    }
    // Stage 2: stride 2
    for (usize i = 0u; i < kFdnLines; i += kHalfLines) {
        for (usize j = 0u; j < 2u; ++j) {
            const f32 a = v[i + j];
            const f32 b = v[i + j + 2u];
            v[i + j] = a + b;
            v[i + j + 2u] = a - b;
        }
    }
    // Stage 3: stride 4
    for (usize j = 0u; j < kHalfLines; ++j) {
        const f32 a = v[j];
        const f32 b = v[j + kHalfLines];
        v[j] = (a + b) * kFdnHadamardScale;
        v[j + kHalfLines] = (a - b) * kFdnHadamardScale;
    }
}

f32 StepWetRt(f32 wet, f32 wet_target, f32 wet_step) noexcept {
    if (wet < wet_target) return std::min(wet_target, wet + wet_step);
    if (wet > wet_target) return std::max(wet_target, wet - wet_step);
    return wet;
}

f32 FlushReverbDenormRt(f32 lp) noexcept {
    return NearZero(lp, kReverbDenormEps) ? 0.0f : lp;
}

template <bool Ramping>
void MixReverbStereoChunkRt(f32* ENGINE_RESTRICT out, const f32* ENGINE_RESTRICT read_l,
                            const f32* ENGINE_RESTRICT read_r, f32* ENGINE_RESTRICT write_l,
                            f32* ENGINE_RESTRICT write_r, usize frames, f32 dry_feed, f32 wet_target, f32 wet_step,
                            f32& wet, f32& lp_l, f32& lp_r) noexcept {
    f32 cur_wet = wet;
    f32 cur_lp_l = lp_l;
    f32 cur_lp_r = lp_r;
    usize offset = 0u;
    while (offset < frames) {
        if constexpr (Ramping) {
            if (cur_wet == wet_target) break;
        }
        const usize end = std::min(frames, offset + kReverbDenormSubChunk);
        for (usize i = offset; i < end; ++i) {
            if constexpr (Ramping) cur_wet = StepWetRt(cur_wet, wet_target, wet_step);
            const f32 delayed_l = read_l[i];
            const f32 delayed_r = read_r[i];
            cur_lp_l = delayed_l * kReverbOneMinusDamp + cur_lp_l * kReverbDamp;
            cur_lp_r = delayed_r * kReverbOneMinusDamp + cur_lp_r * kReverbDamp;
            const f32 dry_l = out[i * 2u];
            const f32 dry_r = out[i * 2u + 1u];
            write_l[i] = dry_l * dry_feed + cur_lp_l * kReverbFeedback;
            write_r[i] = dry_r * dry_feed + cur_lp_r * kReverbFeedback;
            out[i * 2u] = dry_l + delayed_l * cur_wet;
            out[i * 2u + 1u] = dry_r + delayed_r * cur_wet;
        }
        cur_lp_l = FlushReverbDenormRt(cur_lp_l);
        cur_lp_r = FlushReverbDenormRt(cur_lp_r);
        offset = end;
    }
    wet = cur_wet;
    lp_l = cur_lp_l;
    lp_r = cur_lp_r;
    if constexpr (Ramping) {
        if (offset < frames) {
            MixReverbStereoChunkRt<false>(out + offset * 2u, read_l + offset, read_r + offset, write_l + offset,
                                          write_r + offset, frames - offset, dry_feed, wet_target, wet_step, wet, lp_l,
                                          lp_r);
        }
    }
}

void MixReverbGenericChunkRt(f32* ENGINE_RESTRICT out, const f32* ENGINE_RESTRICT read_l,
                             const f32* ENGINE_RESTRICT read_r, f32* ENGINE_RESTRICT write_l,
                             f32* ENGINE_RESTRICT write_r, usize frames, u32 channels, f32 dry_feed, f32 wet_target,
                             f32 wet_step, f32& wet, f32& lp_l, f32& lp_r) noexcept {
    f32 cur_wet = wet;
    f32 cur_lp_l = lp_l;
    f32 cur_lp_r = lp_r;
    usize offset = 0u;
    while (offset < frames) {
        const usize end = std::min(frames, offset + kReverbDenormSubChunk);
        const bool steady = (cur_wet == wet_target);
        for (usize i = offset; i < end; ++i) {
            if (!steady) cur_wet = StepWetRt(cur_wet, wet_target, wet_step);
            const f32 delayed_l = read_l[i];
            const f32 delayed_r = read_r[i];
            cur_lp_l = delayed_l * kReverbOneMinusDamp + cur_lp_l * kReverbDamp;
            cur_lp_r = delayed_r * kReverbOneMinusDamp + cur_lp_r * kReverbDamp;
            const usize off = i * channels;
            const f32 dry = out[off] * dry_feed;
            write_l[i] = dry + cur_lp_l * kReverbFeedback;
            write_r[i] = dry + cur_lp_r * kReverbFeedback;
            const f32 wet_mono = 0.5f * (delayed_l + delayed_r) * cur_wet;
            for (u32 c = 0; c < channels; ++c) out[off + c] += wet_mono;
        }
        cur_lp_l = FlushReverbDenormRt(cur_lp_l);
        cur_lp_r = FlushReverbDenormRt(cur_lp_r);
        offset = end;
    }
    wet = cur_wet;
    lp_l = cur_lp_l;
    lp_r = cur_lp_r;
}

template <typename FdnState>
void StepFdnFrameRt(FdnState& st, usize cursor, f32 in_l, f32 in_r, f32 dry_feed, f32 wet, f32* out_frame, u32 channels,
                    bool flush_denorms) noexcept {
    constexpr usize kMask = FdnState::kDelayFrames - 1u;
    std::array<f32, kFdnLines> tap{};
    f32 wet_l = 0.0f;
    f32 wet_r = 0.0f;
    for (usize k = 0u; k < kFdnLines; ++k) {
        const usize ridx = (cursor + FdnState::kDelayFrames - kFdnDelays[k]) & kMask;
        const f32 d = st.lines[k][ridx];
        st.lp[k] = d * kFdnOneMinusDamp + st.lp[k] * kFdnDamp;
        tap[k] = st.lp[k];
        if ((k & 1u) == 0u) {
            wet_l += d;
        } else {
            wet_r += d;
        }
    }

    Hadamard8InPlace(tap);

    const f32 inj_l = in_l * dry_feed;
    const f32 inj_r = in_r * dry_feed;
    for (usize k = 0u; k < kFdnLines; ++k) {
        const f32 sign = (k & 2u) == 0u ? 1.0f : -1.0f;
        const f32 inj = ((k & 1u) == 0u ? inj_l : inj_r) * sign;
        st.lines[k][cursor] = inj + tap[k] * kFdnFeedback;
    }

    if (flush_denorms) {
        for (usize k = 0u; k < kFdnLines; ++k) st.lp[k] = FlushReverbDenormRt(st.lp[k]);
    }

    if (channels == 2u) {
        out_frame[0] = in_l + wet_l * kFdnOutputScale * wet;
        out_frame[1] = in_r + wet_r * kFdnOutputScale * wet;
    } else {
        const f32 wet_mono = 0.5f * (wet_l + wet_r) * kFdnOutputScale * wet;
        for (u32 c = 0u; c < channels; ++c) out_frame[c] += wet_mono;
    }
}

template <typename FdnState> void ResetFdnReverbStateRt(FdnState& st) noexcept {
    for (auto& line : st.lines) line.fill(0.0f);
    st.lp.fill(0.0f);
    st.cursor = 0u;
    st.wet = 0.0f;
    st.active = false;
}

void DispatchCombChunkRt(f32* out, const f32* read_l, const f32* read_r, f32* write_l, f32* write_r, usize chunk,
                         u32 channels, f32 dry_feed, f32 wet_target, f32 wet_step, f32& wet, f32& lp_l,
                         f32& lp_r) noexcept {
    if (channels != 2u) {
        MixReverbGenericChunkRt(out, read_l, read_r, write_l, write_r, chunk, channels, dry_feed, wet_target, wet_step,
                                wet, lp_l, lp_r);
        return;
    }
    if (wet == wet_target) {
        MixReverbStereoChunkRt<false>(out, read_l, read_r, write_l, write_r, chunk, dry_feed, wet_target, wet_step, wet,
                                      lp_l, lp_r);
    } else {
        MixReverbStereoChunkRt<true>(out, read_l, read_r, write_l, write_r, chunk, dry_feed, wet_target, wet_step, wet,
                                     lp_l, lp_r);
    }
}

} // namespace

void SoundWorld::ApplyFdnReverbRt(f32* out_interleaved, u32 frames, u32 channels, bool active_request) noexcept {
    if (!m_fdn_reverb) return;
    FdnReverbState& st = *m_fdn_reverb;
    if (!active_request && !st.active) return;
    if (active_request) st.active = true;

    constexpr usize kMask = FdnReverbState::kDelayFrames - 1u;
    static_assert((FdnReverbState::kDelayFrames & kMask) == 0u);

    const f32 ramp_frames = std::max(1.0f, static_cast<f32>(m_sample_rate) * 0.01f);
    const f32 wet_step = kFdnWetMax / ramp_frames;
    const f32 wet_target = active_request ? kFdnWetMax : 0.0f;
    const f32 dry_feed = active_request ? kFdnInputScale : 0.0f;

    usize cursor = st.cursor;
    f32 wet = st.wet;
    for (u32 f = 0u; f < frames; ++f) {
        wet = StepWetRt(wet, wet_target, wet_step);
        const usize off = static_cast<usize>(f) * channels;
        const f32 in_l = out_interleaved[off];
        const f32 in_r = channels >= 2u ? out_interleaved[off + 1u] : in_l;
        const bool flush = (f & (kReverbDenormSubChunk - 1u)) == (kReverbDenormSubChunk - 1u);
        StepFdnFrameRt(st, cursor, in_l, in_r, dry_feed, wet, out_interleaved + off, channels, flush);
        cursor = (cursor + 1u) & kMask;
    }

    st.cursor = cursor;
    st.wet = wet;
    if (!active_request && wet <= 0.0f) ResetFdnReverbStateRt(st);
}

void SoundWorld::ApplyReverbRt(f32* out_interleaved, u32 frames, u32 channels) noexcept {
    // Opt-in 8x8 Hadamard FDN StudioHd reverb; default Bypass keeps hardware-parity comb path untouched.
    const ReverbMode mode = m_reverb_mode.load(std::memory_order_acquire);
    const bool want_fdn = (mode == ReverbMode::StudioHd);
    if (want_fdn || (m_fdn_reverb && m_fdn_reverb->active)) {
        ApplyFdnReverbRt(out_interleaved, frames, channels, want_fdn);
        if (want_fdn) return;
    }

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
    f32 lp_l = m_reverb.lp_l;
    f32 lp_r = m_reverb.lp_r;
    f32 wet = m_reverb.wet;
    usize remaining = frames;
    f32* out = out_interleaved;

    while (remaining > 0u) {
        const usize read_l = (cursor + kReverbDelayFrames - kReverbDelayL) & kMask;
        const usize read_r = (cursor + kReverbDelayFrames - kReverbDelayR) & kMask;
        // Capping chunk at kReverbDelayL guarantees disjoint read/write spans with zero modulo indexing.
        usize chunk = std::min({remaining, kReverbDelayL, kReverbDelayFrames - cursor, kReverbDelayFrames - read_l,
                                kReverbDelayFrames - read_r});
        DispatchCombChunkRt(out, delay_l + read_l, delay_r + read_r, delay_l + cursor, delay_r + cursor, chunk,
                            channels, dry_feed, wet_target, wet_step, wet, lp_l, lp_r);
        cursor = (cursor + chunk) & kMask;
        out += chunk * channels;
        remaining -= chunk;
    }

    m_reverb.cursor = cursor;
    m_reverb.lp_l = lp_l;
    m_reverb.lp_r = lp_r;
    m_reverb.wet = wet;

    if (!enabled && wet <= 0.0f) {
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
