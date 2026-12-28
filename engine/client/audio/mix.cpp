#include <engine/core/profile.hpp>

#include "internal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numbers>

namespace client {

using namespace core;

namespace {

void MixSteadyChunkRt(f32* out_interleaved, const f32* clip_pcm, u32 channels, u32 clip_ch, usize frame_cursor,
                      u32 frames_done, usize to_mix, f32 gain, f32 base_scale, f32 gain_l, f32 gain_r) noexcept {
    if (channels == 2u && clip_ch == 2u) {
        MixAddStereoSimd(out_interleaved + static_cast<usize>(frames_done) * 2u, clip_pcm + frame_cursor * 2u, to_mix,
                         gain_l, gain_r);
        return;
    }
    if (channels == 2u && clip_ch == 1u) {
        MixAddMonoToStereoSimd(out_interleaved + static_cast<usize>(frames_done) * 2u, clip_pcm + frame_cursor, to_mix,
                               gain_l, gain_r);
        return;
    }
    const f32 mono_gain = gain * base_scale;
    for (usize f = 0; f < to_mix; ++f) {
        const f32 s = clip_pcm[(frame_cursor + f) * clip_ch];
        for (u32 c = 0; c < channels; ++c) {
            out_interleaved[(static_cast<usize>(frames_done) + f) * channels + c] += s * mono_gain;
        }
    }
}

constexpr f32 kQuarterPi = 0.25f * std::numbers::pi_v<f32>;
constexpr f64 kQuarterPiD = 0.25 * std::numbers::pi_v<f64>;
constexpr f32 kPitchUnityEpsilon = 1e-5f;

struct PanOscillator {
    f64 c = 1.0;
    f64 s = 0.0;
    f64 dc = 1.0;
    f64 ds = 0.0;

    static PanOscillator Make(f32 pan, f32 pan_step) noexcept {
        const f64 angle = (static_cast<f64>(pan) + 1.0) * kQuarterPiD;
        const f64 d_angle = static_cast<f64>(pan_step) * kQuarterPiD;
        return PanOscillator{std::cos(angle), std::sin(angle), std::cos(d_angle), std::sin(d_angle)};
    }

    void Step(f32& pan, f32 target_pan, f32 pan_step, u32& pan_ramp) noexcept {
        if (pan_ramp == 0u) return;
        --pan_ramp;
        if (pan_ramp == 0u) {
            pan = target_pan;
            const f64 angle = (static_cast<f64>(target_pan) + 1.0) * kQuarterPiD;
            c = std::cos(angle);
            s = std::sin(angle);
            return;
        }
        pan += pan_step;
        const f64 next_c = c * dc - s * ds;
        const f64 next_s = s * dc + c * ds;
        c = next_c;
        s = next_s;
    }
};

template <u32 kOutCh, u32 kClipCh>
inline void MixFrameGainPanRt(f32* out, const f32* clip_pcm, usize src_off, usize dst_off, u32 channels, f32 gl, f32 gr,
                              f32 mono_gain) noexcept {
    if constexpr (kOutCh == 2u && kClipCh == 2u) {
        out[dst_off] += clip_pcm[src_off] * gl;
        out[dst_off + 1u] += clip_pcm[src_off + 1u] * gr;
    } else if constexpr (kOutCh == 2u && kClipCh == 1u) {
        const f32 s = clip_pcm[src_off];
        out[dst_off] += s * gl;
        out[dst_off + 1u] += s * gr;
    } else {
        const f32 s = clip_pcm[src_off] * mono_gain;
        for (u32 c = 0u; c < channels; ++c) out[dst_off + c] += s;
    }
}

template <typename VoiceT, u32 kOutCh, u32 kClipCh>
void MixRampingGainOnlyRt(VoiceT& v, f32* out_interleaved, const f32* clip_pcm, u32 channels, u32 clip_ch,
                          u32 frames_done, usize to_mix, f32 base_scale, f32 steady_pan) noexcept {
    const f32 cur_pan = v.use_manual_pan ? v.pan : steady_pan;
    const f32 angle = (cur_pan + 1.0f) * kQuarterPi;
    const f32 pan_l = base_scale * std::cos(angle);
    const f32 pan_r = base_scale * std::sin(angle);
    f32 gain = v.gain;
    const f32 target_gain = v.target_gain;
    const f32 gain_step = v.gain_step;
    u32 gain_ramp = v.gain_ramp_frames;
    const usize src_base = v.frame_cursor;
    for (usize f = 0; f < to_mix; ++f) {
        const usize src_off = (src_base + f) * clip_ch;
        const usize dst_off = (static_cast<usize>(frames_done) + f) * channels;
        MixFrameGainPanRt<kOutCh, kClipCh>(out_interleaved, clip_pcm, src_off, dst_off, channels, gain * pan_l,
                                           gain * pan_r, gain * base_scale);
        internal::AdvanceRampRt(gain, target_gain, gain_step, gain_ramp);
    }
    v.gain = gain;
    v.gain_ramp_frames = gain_ramp;
}

template <typename VoiceT, u32 kOutCh, u32 kClipCh>
void MixRampingPanRt(VoiceT& v, f32* out_interleaved, const f32* clip_pcm, u32 channels, u32 clip_ch, u32 frames_done,
                     usize to_mix, f32 base_scale) noexcept {
    f32 gain = v.gain;
    u32 gain_ramp = v.gain_ramp_frames;
    f32 pan = v.pan;
    u32 pan_ramp = v.pan_ramp_frames;
    PanOscillator osc = PanOscillator::Make(pan, v.pan_step);
    const usize src_base = v.frame_cursor;
    for (usize f = 0u; f < to_mix; ++f) {
        const f32 gb = gain * base_scale;
        const usize src_off = (src_base + f) * clip_ch;
        const usize dst_off = (static_cast<usize>(frames_done) + f) * channels;
        MixFrameGainPanRt<kOutCh, kClipCh>(out_interleaved, clip_pcm, src_off, dst_off, channels,
                                           gb * static_cast<f32>(osc.c), gb * static_cast<f32>(osc.s), gb);
        internal::AdvanceRampRt(gain, v.target_gain, v.gain_step, gain_ramp);
        osc.Step(pan, v.target_pan, v.pan_step, pan_ramp);
    }
    v.gain = gain;
    v.gain_ramp_frames = gain_ramp;
    v.pan = pan;
    v.pan_ramp_frames = pan_ramp;
}

template <typename VoiceT>
void MixRampingChunkRt(VoiceT& v, f32* out_interleaved, const f32* clip_pcm, u32 channels, u32 clip_ch, u32 frames_done,
                       usize to_mix, f32 base_scale, f32 steady_pan) noexcept {
    const bool pan_steady = (v.pan_ramp_frames == 0u) || !v.use_manual_pan;
    if (pan_steady) {
        if (channels == 2u && clip_ch == 2u) {
            MixRampingGainOnlyRt<VoiceT, 2u, 2u>(v, out_interleaved, clip_pcm, channels, clip_ch, frames_done, to_mix,
                                                 base_scale, steady_pan);
        } else if (channels == 2u && clip_ch == 1u) {
            MixRampingGainOnlyRt<VoiceT, 2u, 1u>(v, out_interleaved, clip_pcm, channels, clip_ch, frames_done, to_mix,
                                                 base_scale, steady_pan);
        } else {
            MixRampingGainOnlyRt<VoiceT, 0u, 0u>(v, out_interleaved, clip_pcm, channels, clip_ch, frames_done, to_mix,
                                                 base_scale, steady_pan);
        }
        if (v.pan_ramp_frames > 0u) {
            const u32 advance = static_cast<u32>(std::min<usize>(to_mix, v.pan_ramp_frames));
            v.pan_ramp_frames -= advance;
            v.pan = (v.pan_ramp_frames == 0u) ? v.target_pan : (v.pan + v.pan_step * static_cast<f32>(advance));
        }
        return;
    }
    if (channels == 2u && clip_ch == 2u) {
        MixRampingPanRt<VoiceT, 2u, 2u>(v, out_interleaved, clip_pcm, channels, clip_ch, frames_done, to_mix,
                                        base_scale);
    } else if (channels == 2u && clip_ch == 1u) {
        MixRampingPanRt<VoiceT, 2u, 1u>(v, out_interleaved, clip_pcm, channels, clip_ch, frames_done, to_mix,
                                        base_scale);
    } else {
        MixRampingPanRt<VoiceT, 0u, 0u>(v, out_interleaved, clip_pcm, channels, clip_ch, frames_done, to_mix,
                                        base_scale);
    }
}

f32 SampleLinearRt(const f32* clip_pcm, u32 clip_ch, u32 ch_idx, usize idx0, usize idx1, f32 frac) noexcept {
    const f32 s0 = clip_pcm[idx0 * clip_ch + ch_idx];
    const f32 s1 = clip_pcm[idx1 * clip_ch + ch_idx];
    return s0 + (s1 - s0) * frac;
}

template <u32 kOutCh, u32 kClipCh>
inline void EmitPitchedFrameRt(f32* out, const f32* clip_pcm, u32 channels, u32 clip_ch, usize idx0, usize idx1,
                               f32 frac, usize dst_off, f32 gl, f32 gr, f32 mono_gain) noexcept {
    if constexpr (kOutCh == 2u && kClipCh == 2u) {
        const usize o0 = idx0 * 2u;
        const usize o1 = idx1 * 2u;
        out[dst_off] += (clip_pcm[o0] + (clip_pcm[o1] - clip_pcm[o0]) * frac) * gl;
        out[dst_off + 1u] += (clip_pcm[o0 + 1u] + (clip_pcm[o1 + 1u] - clip_pcm[o0 + 1u]) * frac) * gr;
    } else if constexpr (kOutCh == 2u && kClipCh == 1u) {
        const f32 s0 = clip_pcm[idx0];
        const f32 s = s0 + (clip_pcm[idx1] - s0) * frac;
        out[dst_off] += s * gl;
        out[dst_off + 1u] += s * gr;
    } else {
        const f32 s = SampleLinearRt(clip_pcm, clip_ch, 0u, idx0, idx1, frac) * mono_gain;
        for (u32 c = 0u; c < channels; ++c) out[dst_off + c] += s;
    }
}

template <u32 kOutCh, u32 kClipCh>
inline void EmitPitchedFrameFastRt(f32* dst, const f32* clip_pcm, u32 channels, u32 clip_ch, usize idx0, f32 frac,
                                   f32 gl, f32 gr, f32 mono_gain) noexcept {
    if constexpr (kOutCh == 2u && kClipCh == 2u) {
        constexpr usize kNextRightOffset = 3u;
        const f32* p = clip_pcm + idx0 * 2u;
        dst[0] += (p[0] + (p[2] - p[0]) * frac) * gl;
        dst[1] += (p[1] + (p[kNextRightOffset] - p[1]) * frac) * gr;
    } else if constexpr (kOutCh == 2u && kClipCh == 1u) {
        const f32 s0 = clip_pcm[idx0];
        const f32 s = s0 + (clip_pcm[idx0 + 1u] - s0) * frac;
        dst[0] += s * gl;
        dst[1] += s * gr;
    } else {
        const f32 s = SampleLinearRt(clip_pcm, clip_ch, 0u, idx0, idx0 + 1u, frac) * mono_gain;
        for (u32 c = 0u; c < channels; ++c) dst[c] += s;
    }
}

struct PitchedLoopState {
    f64 pos = 0.0;
    f64 step = 1.0;
    f32 base_scale = 1.0f;
    f32 pan_l = 1.0f;
    f32 pan_r = 1.0f;
    f32 gain = 1.0f;
    f32 target_gain = 1.0f;
    f32 gain_step = 0.0f;
    u32 gain_ramp = 0u;
    f32 pan = 0.0f;
    f32 target_pan = 0.0f;
    f32 pan_step = 0.0f;
    u32 pan_ramp = 0u;
    PanOscillator osc{};
    bool ramp_pan_live = false;
};

template <u32 kOutCh, u32 kClipCh, bool kRamping>
inline void EmitPitchedOneRt(PitchedLoopState& st, f32* dst, const f32* clip_pcm, u32 channels, u32 clip_ch, usize idx0,
                             f32 frac) noexcept {
    if constexpr (!kRamping) {
        EmitPitchedFrameFastRt<kOutCh, kClipCh>(dst, clip_pcm, channels, clip_ch, idx0, frac, st.gain * st.pan_l,
                                                st.gain * st.pan_r, st.gain * st.base_scale);
        return;
    }
    const f32 gl = st.ramp_pan_live ? (st.gain * st.base_scale * static_cast<f32>(st.osc.c)) : (st.gain * st.pan_l);
    const f32 gr = st.ramp_pan_live ? (st.gain * st.base_scale * static_cast<f32>(st.osc.s)) : (st.gain * st.pan_r);
    EmitPitchedFrameFastRt<kOutCh, kClipCh>(dst, clip_pcm, channels, clip_ch, idx0, frac, gl, gr,
                                            st.gain * st.base_scale);
    internal::AdvanceRampRt(st.gain, st.target_gain, st.gain_step, st.gain_ramp);
    if (st.ramp_pan_live) {
        st.osc.Step(st.pan, st.target_pan, st.pan_step, st.pan_ramp);
    } else {
        internal::AdvanceRampRt(st.pan, st.target_pan, st.pan_step, st.pan_ramp);
    }
}

template <u32 kOutCh, u32 kClipCh, bool kRamping>
void MixPitchedSafeSpanRt(PitchedLoopState& st, f32* dst, const f32* clip_pcm, u32 channels, u32 clip_ch,
                          u32 safe) noexcept {
    const f32 fixed_gl = st.gain * st.pan_l;
    const f32 fixed_gr = st.gain * st.pan_r;
    const f32 fixed_mono = st.gain * st.base_scale;
    f64 pos = st.pos;
    const f64 step = st.step;
    for (u32 k = 0u; k < safe; ++k, dst += channels) {
        const auto idx0 = static_cast<usize>(pos);
        const f32 frac = static_cast<f32>(pos - static_cast<f64>(idx0));
        if constexpr (!kRamping) {
            EmitPitchedFrameFastRt<kOutCh, kClipCh>(dst, clip_pcm, channels, clip_ch, idx0, frac, fixed_gl, fixed_gr,
                                                    fixed_mono);
        } else {
            EmitPitchedOneRt<kOutCh, kClipCh, true>(st, dst, clip_pcm, channels, clip_ch, idx0, frac);
        }
        pos += step;
    }
    st.pos = pos;
}

template <u32 kOutCh, u32 kClipCh, bool kRamping>
void MixPitchedBoundaryRt(PitchedLoopState& st, f32* out, const f32* clip_pcm, usize clip_frames, u32 channels,
                          u32 clip_ch, u32 f, bool looping) noexcept {
    const auto idx0 = static_cast<usize>(st.pos);
    usize idx1 = idx0;
    if (idx0 + 1u < clip_frames) {
        idx1 = idx0 + 1u;
    } else if (looping) {
        idx1 = 0u;
    }
    const f32 frac = static_cast<f32>(st.pos - static_cast<f64>(idx0));
    const usize dst_off = static_cast<usize>(f) * channels;
    const f32 gl =
        (kRamping && st.ramp_pan_live) ? (st.gain * st.base_scale * static_cast<f32>(st.osc.c)) : (st.gain * st.pan_l);
    const f32 gr =
        (kRamping && st.ramp_pan_live) ? (st.gain * st.base_scale * static_cast<f32>(st.osc.s)) : (st.gain * st.pan_r);
    EmitPitchedFrameRt<kOutCh, kClipCh>(out, clip_pcm, channels, clip_ch, idx0, idx1, frac, dst_off, gl, gr,
                                        st.gain * st.base_scale);
    if constexpr (kRamping) {
        internal::AdvanceRampRt(st.gain, st.target_gain, st.gain_step, st.gain_ramp);
        if (st.ramp_pan_live) {
            st.osc.Step(st.pan, st.target_pan, st.pan_step, st.pan_ramp);
        } else {
            internal::AdvanceRampRt(st.pan, st.target_pan, st.pan_step, st.pan_ramp);
        }
    }
    st.pos += st.step;
}

template <typename VoiceT, u32 kOutCh, u32 kClipCh, bool kRamping>
void MixPitchedLoopRt(VoiceT& v, f32* out_interleaved, const f32* clip_pcm, usize clip_frames, u32 frames, u32 channels,
                      u32 clip_ch, f32 base_scale, f32 steady_pan) noexcept {
    const f64 clip_len = static_cast<f64>(clip_frames);
    const f64 safe_limit = clip_len - 1.0;
    const f32 fixed_pan = v.use_manual_pan ? v.pan : steady_pan;
    const f32 fixed_angle = (fixed_pan + 1.0f) * kQuarterPi;
    const bool ramp_pan_live = kRamping && v.use_manual_pan && v.pan_ramp_frames > 0u;
    PitchedLoopState st{
        .pos = static_cast<f64>(v.frame_cursor) + v.frame_frac,
        .step = static_cast<f64>(v.pitch_ratio),
        .base_scale = base_scale,
        .pan_l = base_scale * std::cos(fixed_angle),
        .pan_r = base_scale * std::sin(fixed_angle),
        .gain = v.gain,
        .target_gain = v.target_gain,
        .gain_step = v.gain_step,
        .gain_ramp = v.gain_ramp_frames,
        .pan = v.pan,
        .target_pan = v.target_pan,
        .pan_step = v.pan_step,
        .pan_ramp = v.pan_ramp_frames,
        .osc = ramp_pan_live ? PanOscillator::Make(v.pan, v.pan_step) : PanOscillator{},
        .ramp_pan_live = ramp_pan_live,
    };
    u32 f = 0u;
    while (f < frames) {
        if (st.pos >= clip_len) {
            if (!v.looping) {
                v.active = false;
                break;
            }
            const f64 over = st.pos - clip_len;
            st.pos = (over < clip_len) ? over : std::fmod(over, clip_len);
        }
        u32 safe = (st.step > 0.0 && st.pos < safe_limit)
                       ? static_cast<u32>(std::min<f64>(static_cast<f64>(frames - f), (safe_limit - st.pos) / st.step))
                       : 0u;
        if (safe > 0u && st.pos + static_cast<f64>(safe - 1u) * st.step >= safe_limit) --safe;
        if (safe > 0u) {
            MixPitchedSafeSpanRt<kOutCh, kClipCh, kRamping>(st, out_interleaved + static_cast<usize>(f) * channels,
                                                            clip_pcm, channels, clip_ch, safe);
            f += safe;
            continue;
        }
        MixPitchedBoundaryRt<kOutCh, kClipCh, kRamping>(st, out_interleaved, clip_pcm, clip_frames, channels, clip_ch,
                                                        f, v.looping);
        ++f;
    }
    const auto whole = static_cast<usize>(st.pos);
    v.frame_cursor = whole;
    v.frame_frac = st.pos - static_cast<f64>(whole);
    v.gain = st.gain;
    v.gain_ramp_frames = st.gain_ramp;
    v.pan = st.pan;
    v.pan_ramp_frames = st.pan_ramp;
}

template <typename VoiceT>
void MixPitchedVoiceRt(VoiceT& v, f32* out_interleaved, const f32* clip_pcm, usize clip_frames, u32 frames,
                       u32 channels, u32 clip_ch, f32 base_scale, f32 steady_pan) noexcept {
    const bool ramping = v.gain_ramp_frames > 0u || v.pan_ramp_frames > 0u;
    if (channels == 2u && clip_ch == 2u) {
        ramping ? MixPitchedLoopRt<VoiceT, 2u, 2u, true>(v, out_interleaved, clip_pcm, clip_frames, frames, channels,
                                                         clip_ch, base_scale, steady_pan)
                : MixPitchedLoopRt<VoiceT, 2u, 2u, false>(v, out_interleaved, clip_pcm, clip_frames, frames, channels,
                                                          clip_ch, base_scale, steady_pan);
    } else if (channels == 2u && clip_ch == 1u) {
        ramping ? MixPitchedLoopRt<VoiceT, 2u, 1u, true>(v, out_interleaved, clip_pcm, clip_frames, frames, channels,
                                                         clip_ch, base_scale, steady_pan)
                : MixPitchedLoopRt<VoiceT, 2u, 1u, false>(v, out_interleaved, clip_pcm, clip_frames, frames, channels,
                                                          clip_ch, base_scale, steady_pan);
    } else {
        ramping ? MixPitchedLoopRt<VoiceT, 0u, 0u, true>(v, out_interleaved, clip_pcm, clip_frames, frames, channels,
                                                         clip_ch, base_scale, steady_pan)
                : MixPitchedLoopRt<VoiceT, 0u, 0u, false>(v, out_interleaved, clip_pcm, clip_frames, frames, channels,
                                                          clip_ch, base_scale, steady_pan);
    }
}

template <typename VoiceT>
void MixVoiceRt(VoiceT& v, f32* out_interleaved, u32 frames, u32 channels, f32 sfx_bus, Vec3 listener_pos,
                Vec3 listener_right) noexcept {
    if (!v.active || v.clip == nullptr || v.clip->channels == 0) return;

    const u32 clip_ch = v.clip->channels;
    const usize clip_frames = v.clip->pcm_interleaved.size() / clip_ch;
    if (clip_frames == 0) {
        v.active = false;
        return;
    }

    const Vec3 rel = v.pos - listener_pos;
    const f32 dist = std::sqrt(rel.x * rel.x + rel.y * rel.y + rel.z * rel.z);
    const f32 base_scale = sfx_bus / (1.0f + 0.1f * dist);
    const f32 steady_pan = v.use_manual_pan ? v.pan : internal::ComputeSpatialPan(v.pos, listener_pos, listener_right);
    const f32* clip_pcm = v.clip->pcm_interleaved.data();

    if (std::abs(v.pitch_ratio - 1.0f) > kPitchUnityEpsilon || v.frame_frac > 0.0) {
        MixPitchedVoiceRt(v, out_interleaved, clip_pcm, clip_frames, frames, channels, clip_ch, base_scale, steady_pan);
        return;
    }

    const bool ramping = v.gain_ramp_frames > 0u || v.pan_ramp_frames > 0u;

    // Constant-power stereo pan law (cos/sin, zero -3 dB center dip).
    const f32 steady_angle = (steady_pan + 1.0f) * kQuarterPi;
    const f32 steady_gain_l = v.gain * base_scale * std::cos(steady_angle);
    const f32 steady_gain_r = v.gain * base_scale * std::sin(steady_angle);

    u32 frames_done = 0;
    while (frames_done < frames) {
        const usize avail = clip_frames - v.frame_cursor;
        const usize to_mix = std::min<usize>(avail, static_cast<usize>(frames - frames_done));
        if (!ramping) {
            MixSteadyChunkRt(out_interleaved, clip_pcm, channels, clip_ch, v.frame_cursor, frames_done, to_mix, v.gain,
                             base_scale, steady_gain_l, steady_gain_r);
        } else {
            MixRampingChunkRt(v, out_interleaved, clip_pcm, channels, clip_ch, frames_done, to_mix, base_scale,
                              steady_pan);
        }

        v.frame_cursor += to_mix;
        frames_done += static_cast<u32>(to_mix);
        if (v.frame_cursor >= clip_frames) {
            if (!v.looping) {
                v.active = false;
                return;
            }
            v.frame_cursor = 0;
        }
    }
}

void MixSynthNodeRt(const AudioSynthNode& synth, f32 bus_gain, MutSpan<f32> scratch, f32* out_interleaved, u32 frames,
                    u32 channels, u32 sample_rate) noexcept {
    if (synth.render_fn == nullptr || bus_gain <= 0.0f) return;
    const usize max_scratch_frames = scratch.size() / channels;
    u32 offset = 0;
    while (offset < frames) {
        const u32 chunk = static_cast<u32>(std::min<usize>(max_scratch_frames, static_cast<usize>(frames - offset)));
        if (chunk == 0) break;
        std::memset(scratch.data(), 0, static_cast<usize>(chunk) * channels * sizeof(f32));
        synth.render_fn(synth.userdata, scratch.data(), chunk, channels, sample_rate);
        if (channels == 2u) {
            MixAddStereoSimd(out_interleaved + static_cast<usize>(offset) * 2u, scratch.data(), chunk, bus_gain,
                             bus_gain);
        } else {
            const usize sc = static_cast<usize>(chunk) * channels;
            f32* dst = out_interleaved + static_cast<usize>(offset) * channels;
            for (usize i = 0; i < sc; ++i) dst[i] += scratch[i] * bus_gain;
        }
        offset += chunk;
    }
}

void ApplyBusMixRt(f32* out_interleaved, usize total_samples, u32 channels, f32 master_bus,
                   bool downmix_mono) noexcept {
    if (downmix_mono && channels == 2u) {
        DownmixStereoToMonoSimd(out_interleaved, total_samples / 2u, master_bus);
    } else if (master_bus != 1.0f) {
        ScaleBufferSimd(out_interleaved, total_samples, master_bus);
    }
}

u32 CountAudibleFramesRt(const f32* out_interleaved, usize total_samples, u32 channels) noexcept {
    if (channels == 2u) {
        return CountAudibleFramesStereoSimd(out_interleaved, total_samples / 2u, kEpsilon<f32>);
    }
    u32 audible = 0;
    for (usize i = 0; i < total_samples; i += channels) {
        for (u32 c = 0; c < channels; ++c) {
            if (NearZero(out_interleaved[i + c])) continue;
            ++audible;
            break;
        }
    }
    return audible;
}

} // namespace

void SoundWorld::RenderAudioFrames(f32* out_interleaved, u32 frames, u32 channels) noexcept {
    ENGINE_PROFILE_ZONE_NAMED("audio_render_frames");
    if (out_interleaved == nullptr || frames == 0 || channels == 0) return;

    const bool trace_on = m_trace_enabled.load(std::memory_order_relaxed);
    std::chrono::steady_clock::time_point trace_start{};
    if (trace_on) trace_start = std::chrono::steady_clock::now();

    DrainCommandsRt();

    const usize total_samples = static_cast<usize>(frames) * channels;
    std::memset(out_interleaved, 0, total_samples * sizeof(f32));

    const f32 sfx_bus = m_sfx_gain.load(std::memory_order_relaxed);
    u32 active_count = 0u;
    for (usize idx = 0u; idx < m_voices.size(); ++idx) {
        Voice& v = m_voices[idx];
        MixVoiceRt(v, out_interleaved, frames, channels, sfx_bus, m_listener_pos, m_listener_right);
        if (v.active) ++active_count;
        if (idx < kVoiceMeterSlots) {
            const f32 level = v.active ? std::clamp(v.gain * sfx_bus, 0.0f, 1.0f) : 0.0f;
            m_voice_levels[idx].store(level, std::memory_order_relaxed);
        }
    }
    for (usize idx = m_voices.size(); idx < kVoiceMeterSlots; ++idx) {
        m_voice_levels[idx].store(0.0f, std::memory_order_relaxed);
    }
    m_active_voice_count.store(active_count, std::memory_order_relaxed);

    // Mix all concurrent C-ABI AudioSynthNode buses using pre-allocated m_synth_scratch (zero heap allocations).
    u32 active_buses = 0u;
    for (const SynthBusSlot& bus : m_synth_buses) {
        if (!bus.active) continue;
        ++active_buses;
        MixSynthNodeRt(bus.node, bus.gain, m_synth_scratch, out_interleaved, frames, channels, m_sample_rate);
    }

    ApplyReverbRt(out_interleaved, frames, channels);

    const f32 master_bus = m_master_gain.load(std::memory_order_relaxed);
    const bool downmix_mono = m_mono.load(std::memory_order_relaxed);
    ApplyBusMixRt(out_interleaved, total_samples, channels, master_bus, downmix_mono);

    m_audible_frames.fetch_add(CountAudibleFramesRt(out_interleaved, total_samples, channels),
                               std::memory_order_release);
    m_rendered_frames.fetch_add(frames, std::memory_order_release);

    if (trace_on) {
        const auto trace_end = std::chrono::steady_clock::now();
        const u64 start_us = static_cast<u64>(
            std::chrono::duration_cast<std::chrono::microseconds>(trace_start.time_since_epoch()).count());
        const u32 dur_us = static_cast<u32>(
            std::max<i64>(0, std::chrono::duration_cast<std::chrono::microseconds>(trace_end - trace_start).count()));
        RecordTraceEventRt(start_us, dur_us, frames, active_count, active_buses);
    }
}

} // namespace client
