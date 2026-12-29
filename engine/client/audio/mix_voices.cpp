#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace client {

using namespace core;

namespace {

constexpr f32 kQuarterPi = 0.25f * std::numbers::pi_v<f32>;
constexpr f64 kQuarterPiD = 0.25 * std::numbers::pi_v<f64>;
constexpr f32 kPitchUnityEpsilon = 1e-5f;

struct VoiceMixDesc {
    f32* out = nullptr;
    const f32* clip_pcm = nullptr;
    usize clip_frames = 0u;
    usize src_offset = 0u;
    u32 dst_offset = 0u;
    usize frame_count = 0u;
    u32 out_channels = 0u;
    u32 clip_channels = 0u;
    f32 gain = 1.0f;
    f32 base_scale = 1.0f;
    f32 steady_pan = 0.0f;
    f32 gain_l = 1.0f;
    f32 gain_r = 1.0f;
};

struct FrameGainPan {
    f32 gl = 0.0f;
    f32 gr = 0.0f;
    f32 mono = 0.0f;
};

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
        s = s * dc + c * ds;
        c = next_c;
    }
};

template <typename Fn> inline void DispatchChannels(u32 out_ch, u32 clip_ch, Fn&& fn) noexcept {
    if (out_ch == 2u && clip_ch == 2u) {
        fn.template operator()<2u, 2u>();
    } else if (out_ch == 2u && clip_ch == 1u) {
        fn.template operator()<2u, 1u>();
    } else {
        fn.template operator()<0u, 0u>();
    }
}

void MixSteadyChunkRt(const VoiceMixDesc& d) noexcept {
    if (d.out_channels == 2u && d.clip_channels == 2u) {
        MixAddStereoSimd(d.out + static_cast<usize>(d.dst_offset) * 2u, d.clip_pcm + d.src_offset * 2u, d.frame_count,
                         d.gain_l, d.gain_r);
        return;
    }
    if (d.out_channels == 2u && d.clip_channels == 1u) {
        MixAddMonoToStereoSimd(d.out + static_cast<usize>(d.dst_offset) * 2u, d.clip_pcm + d.src_offset, d.frame_count,
                               d.gain_l, d.gain_r);
        return;
    }
    const f32 mono_gain = d.gain * d.base_scale;
    for (usize f = 0u; f < d.frame_count; ++f) {
        const f32 s = d.clip_pcm[(d.src_offset + f) * d.clip_channels];
        for (u32 c = 0u; c < d.out_channels; ++c) {
            d.out[(static_cast<usize>(d.dst_offset) + f) * d.out_channels + c] += s * mono_gain;
        }
    }
}

template <u32 kOutCh, u32 kClipCh>
inline void MixFrameGainPanRt(const VoiceMixDesc& d, usize src_off, usize dst_off, const FrameGainPan& gp) noexcept {
    if constexpr (kOutCh == 2u && kClipCh == 2u) {
        d.out[dst_off] += d.clip_pcm[src_off] * gp.gl;
        d.out[dst_off + 1u] += d.clip_pcm[src_off + 1u] * gp.gr;
    } else if constexpr (kOutCh == 2u && kClipCh == 1u) {
        const f32 s = d.clip_pcm[src_off];
        d.out[dst_off] += s * gp.gl;
        d.out[dst_off + 1u] += s * gp.gr;
    } else {
        const f32 s = d.clip_pcm[src_off] * gp.mono;
        for (u32 c = 0u; c < d.out_channels; ++c) d.out[dst_off + c] += s;
    }
}

template <typename VoiceT, u32 kOutCh, u32 kClipCh>
void MixRampingGainOnlyRt(VoiceT& v, const VoiceMixDesc& d) noexcept {
    const f32 cur_pan = v.use_manual_pan ? v.pan : d.steady_pan;
    const f32 angle = (cur_pan + 1.0f) * kQuarterPi;
    const f32 pan_l = d.base_scale * std::cos(angle);
    const f32 pan_r = d.base_scale * std::sin(angle);
    f32 gain = v.gain;
    u32 gain_ramp = v.gain_ramp_frames;
    const usize src_base = v.frame_cursor;
    for (usize f = 0u; f < d.frame_count; ++f) {
        MixFrameGainPanRt<kOutCh, kClipCh>(d, (src_base + f) * d.clip_channels,
                                           (static_cast<usize>(d.dst_offset) + f) * d.out_channels,
                                           FrameGainPan{gain * pan_l, gain * pan_r, gain * d.base_scale});
        internal::AdvanceRampRt(gain, v.target_gain, v.gain_step, gain_ramp);
    }
    v.gain = gain;
    v.gain_ramp_frames = gain_ramp;
}

template <typename VoiceT, u32 kOutCh, u32 kClipCh> void MixRampingPanRt(VoiceT& v, const VoiceMixDesc& d) noexcept {
    f32 gain = v.gain;
    u32 gain_ramp = v.gain_ramp_frames;
    f32 pan = v.pan;
    u32 pan_ramp = v.pan_ramp_frames;
    PanOscillator osc = PanOscillator::Make(pan, v.pan_step);
    const usize src_base = v.frame_cursor;
    for (usize f = 0u; f < d.frame_count; ++f) {
        const f32 gb = gain * d.base_scale;
        MixFrameGainPanRt<kOutCh, kClipCh>(
            d, (src_base + f) * d.clip_channels, (static_cast<usize>(d.dst_offset) + f) * d.out_channels,
            FrameGainPan{gb * static_cast<f32>(osc.c), gb * static_cast<f32>(osc.s), gb});
        internal::AdvanceRampRt(gain, v.target_gain, v.gain_step, gain_ramp);
        osc.Step(pan, v.target_pan, v.pan_step, pan_ramp);
    }
    v.gain = gain;
    v.gain_ramp_frames = gain_ramp;
    v.pan = pan;
    v.pan_ramp_frames = pan_ramp;
}

template <typename VoiceT> void MixRampingChunkRt(VoiceT& v, const VoiceMixDesc& d) noexcept {
    const bool pan_steady = (v.pan_ramp_frames == 0u) || !v.use_manual_pan;
    if (pan_steady) {
        DispatchChannels(d.out_channels, d.clip_channels,
                         [&]<u32 kOutCh, u32 kClipCh>() { MixRampingGainOnlyRt<VoiceT, kOutCh, kClipCh>(v, d); });
        if (v.pan_ramp_frames > 0u) {
            const u32 advance = static_cast<u32>(std::min<usize>(d.frame_count, v.pan_ramp_frames));
            v.pan_ramp_frames -= advance;
            v.pan = (v.pan_ramp_frames == 0u) ? v.target_pan : (v.pan + v.pan_step * static_cast<f32>(advance));
        }
        return;
    }
    DispatchChannels(d.out_channels, d.clip_channels,
                     [&]<u32 kOutCh, u32 kClipCh>() { MixRampingPanRt<VoiceT, kOutCh, kClipCh>(v, d); });
}

template <u32 kOutCh, u32 kClipCh>
inline void EmitPitchedFrameRt(const VoiceMixDesc& d, f32* dst, usize idx0, usize idx1, f32 frac,
                               const FrameGainPan& gp) noexcept {
    if constexpr (kOutCh == 2u && kClipCh == 2u) {
        const usize o0 = idx0 * 2u;
        const usize o1 = idx1 * 2u;
        dst[0] += (d.clip_pcm[o0] + (d.clip_pcm[o1] - d.clip_pcm[o0]) * frac) * gp.gl;
        dst[1] += (d.clip_pcm[o0 + 1u] + (d.clip_pcm[o1 + 1u] - d.clip_pcm[o0 + 1u]) * frac) * gp.gr;
    } else if constexpr (kOutCh == 2u && kClipCh == 1u) {
        const f32 s0 = d.clip_pcm[idx0];
        const f32 s = s0 + (d.clip_pcm[idx1] - s0) * frac;
        dst[0] += s * gp.gl;
        dst[1] += s * gp.gr;
    } else {
        const f32 s0 = d.clip_pcm[idx0 * d.clip_channels];
        const f32 s1 = d.clip_pcm[idx1 * d.clip_channels];
        const f32 s = (s0 + (s1 - s0) * frac) * gp.mono;
        for (u32 c = 0u; c < d.out_channels; ++c) dst[c] += s;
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

template <bool kRamping> [[nodiscard]] inline FrameGainPan ComputePitchedGainPan(const PitchedLoopState& st) noexcept {
    if constexpr (kRamping) {
        if (st.ramp_pan_live) {
            const f32 gb = st.gain * st.base_scale;
            return FrameGainPan{gb * static_cast<f32>(st.osc.c), gb * static_cast<f32>(st.osc.s), gb};
        }
    }
    return FrameGainPan{st.gain * st.pan_l, st.gain * st.pan_r, st.gain * st.base_scale};
}

inline void AdvancePitchedRamps(PitchedLoopState& st) noexcept {
    internal::AdvanceRampRt(st.gain, st.target_gain, st.gain_step, st.gain_ramp);
    if (st.ramp_pan_live) {
        st.osc.Step(st.pan, st.target_pan, st.pan_step, st.pan_ramp);
    } else {
        internal::AdvanceRampRt(st.pan, st.target_pan, st.pan_step, st.pan_ramp);
    }
}

template <typename VoiceT, u32 kOutCh, u32 kClipCh, bool kRamping>
void MixPitchedLoopRt(VoiceT& v, const VoiceMixDesc& d) noexcept {
    const f64 clip_len = static_cast<f64>(d.clip_frames);
    const f64 safe_limit = clip_len - 1.0;
    const f32 fixed_pan = v.use_manual_pan ? v.pan : d.steady_pan;
    const f32 fixed_angle = (fixed_pan + 1.0f) * kQuarterPi;
    const bool ramp_pan_live = kRamping && v.use_manual_pan && v.pan_ramp_frames > 0u;
    PitchedLoopState st{
        .pos = static_cast<f64>(v.frame_cursor) + v.frame_frac,
        .step = static_cast<f64>(v.pitch_ratio),
        .base_scale = d.base_scale,
        .pan_l = d.base_scale * std::cos(fixed_angle),
        .pan_r = d.base_scale * std::sin(fixed_angle),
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
    const FrameGainPan fixed_gp{st.gain * st.pan_l, st.gain * st.pan_r, st.gain * st.base_scale};
    const auto frames = static_cast<u32>(d.frame_count);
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
            f32* dst = d.out + static_cast<usize>(f) * d.out_channels;
            f64 pos = st.pos;
            for (u32 k = 0u; k < safe; ++k, dst += d.out_channels) {
                const auto idx0 = static_cast<usize>(pos);
                const f32 frac = static_cast<f32>(pos - static_cast<f64>(idx0));
                if constexpr (!kRamping) {
                    EmitPitchedFrameRt<kOutCh, kClipCh>(d, dst, idx0, idx0 + 1u, frac, fixed_gp);
                } else {
                    EmitPitchedFrameRt<kOutCh, kClipCh>(d, dst, idx0, idx0 + 1u, frac, ComputePitchedGainPan<true>(st));
                    AdvancePitchedRamps(st);
                }
                pos += st.step;
            }
            st.pos = pos;
            f += safe;
            continue;
        }
        const auto idx0 = static_cast<usize>(st.pos);
        usize idx1 = idx0;
        if (idx0 + 1u < d.clip_frames) {
            idx1 = idx0 + 1u;
        } else if (v.looping) {
            idx1 = 0u;
        }
        const f32 frac = static_cast<f32>(st.pos - static_cast<f64>(idx0));
        EmitPitchedFrameRt<kOutCh, kClipCh>(d, d.out + static_cast<usize>(f) * d.out_channels, idx0, idx1, frac,
                                            ComputePitchedGainPan<kRamping>(st));
        if constexpr (kRamping) AdvancePitchedRamps(st);
        st.pos += st.step;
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
void MixVoiceRt(VoiceT& v, f32* out, u32 frames, u32 channels, Vec3 listener_pos, Vec3 listener_right,
                f32 sfx_bus) noexcept {
    if (!v.active || v.clip == nullptr || v.clip->channels == 0u) return;

    const u32 clip_ch = v.clip->channels;
    const usize clip_frames = v.clip->pcm_interleaved.size() / clip_ch;
    if (clip_frames == 0u) {
        v.active = false;
        return;
    }

    const Vec3 rel = v.pos - listener_pos;
    const f32 dist = std::sqrt(rel.x * rel.x + rel.y * rel.y + rel.z * rel.z);
    const f32 base_scale = sfx_bus / (1.0f + 0.1f * dist);
    const f32 steady_pan = v.use_manual_pan ? v.pan : internal::ComputeSpatialPan(v.pos, listener_pos, listener_right);

    VoiceMixDesc desc{
        .out = nullptr,
        .clip_pcm = v.clip->pcm_interleaved.data(),
        .clip_frames = clip_frames,
        .src_offset = v.frame_cursor,
        .dst_offset = 0u,
        .frame_count = frames,
        .out_channels = channels,
        .clip_channels = clip_ch,
        .gain = v.gain,
        .base_scale = base_scale,
        .steady_pan = steady_pan,
        .gain_l = 0.0f,
        .gain_r = 0.0f,
    };
    desc.out = out;

    const bool ramping = v.gain_ramp_frames > 0u || v.pan_ramp_frames > 0u;
    if (std::abs(v.pitch_ratio - 1.0f) > kPitchUnityEpsilon || v.frame_frac > 0.0) {
        DispatchChannels(desc.out_channels, desc.clip_channels, [&]<u32 kOutCh, u32 kClipCh>() {
            ramping ? MixPitchedLoopRt<VoiceT, kOutCh, kClipCh, true>(v, desc)
                    : MixPitchedLoopRt<VoiceT, kOutCh, kClipCh, false>(v, desc);
        });
        return;
    }

    const f32 steady_angle = (steady_pan + 1.0f) * kQuarterPi;
    desc.gain_l = v.gain * base_scale * std::cos(steady_angle);
    desc.gain_r = v.gain * base_scale * std::sin(steady_angle);

    u32 frames_done = 0u;
    while (frames_done < frames) {
        const usize avail = clip_frames - v.frame_cursor;
        const usize to_mix = std::min<usize>(avail, static_cast<usize>(frames - frames_done));
        desc.src_offset = v.frame_cursor;
        desc.dst_offset = frames_done;
        desc.frame_count = to_mix;
        if (!ramping) {
            MixSteadyChunkRt(desc);
        } else {
            MixRampingChunkRt(v, desc);
        }

        v.frame_cursor += to_mix;
        frames_done += static_cast<u32>(to_mix);
        if (v.frame_cursor >= clip_frames) {
            if (!v.looping) {
                v.active = false;
                return;
            }
            v.frame_cursor = 0u;
        }
    }
}

} // namespace

void SoundWorld::MixVoicesRt(f32* out_interleaved, u32 frames, u32 channels, f32 sfx_bus, u32& active_count,
                             bool& had_voice_output) noexcept {
    active_count = 0u;
    had_voice_output = false;
    for (usize idx = 0u; idx < m_voices.size(); ++idx) {
        Voice& v = m_voices[idx];
        const bool was_active = v.active;
        MixVoiceRt(v, out_interleaved, frames, channels, m_listener_pos, m_listener_right, sfx_bus);
        if (was_active) had_voice_output = true;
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
}

} // namespace client
