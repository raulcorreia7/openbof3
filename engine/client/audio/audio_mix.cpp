#include <engine/core/profile.hpp>

#include "audio_internal.hpp"

#include <algorithm>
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
        const f32* src = clip_pcm + frame_cursor;
        f32* dst = out_interleaved + static_cast<usize>(frames_done) * 2u;
        for (usize f = 0; f < to_mix; ++f) {
            const f32 s = src[f];
            dst[f * 2u] += s * gain_l;
            dst[f * 2u + 1u] += s * gain_r;
        }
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

void MixSampleFrameRt(f32* out_interleaved, const f32* clip_pcm, usize src_off, usize dst_off, u32 channels,
                      u32 clip_ch, f32 gl, f32 gr, f32 mono_gain) noexcept {
    if (channels == 2u && clip_ch == 2u) {
        out_interleaved[dst_off] += clip_pcm[src_off] * gl;
        out_interleaved[dst_off + 1u] += clip_pcm[src_off + 1u] * gr;
        return;
    }
    const f32 s = clip_pcm[src_off];
    if (channels == 2u && clip_ch == 1u) {
        out_interleaved[dst_off] += s * gl;
        out_interleaved[dst_off + 1u] += s * gr;
        return;
    }
    for (u32 c = 0; c < channels; ++c) out_interleaved[dst_off + c] += s * mono_gain;
}

template <typename VoiceT>
void MixRampingChunkRt(VoiceT& v, f32* out_interleaved, const f32* clip_pcm, u32 channels, u32 clip_ch, u32 frames_done,
                       usize to_mix, f32 base_scale, f32 steady_pan) noexcept {
    if (v.pan_ramp_frames == 0u) {
        const f32 cur_pan = v.use_manual_pan ? v.pan : steady_pan;
        const f32 angle = (cur_pan + 1.0f) * (0.25f * std::numbers::pi_v<f32>);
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
            MixSampleFrameRt(out_interleaved, clip_pcm, src_off, dst_off, channels, clip_ch, gain * pan_l, gain * pan_r,
                             gain * base_scale);
            detail::AdvanceRampRt(gain, target_gain, gain_step, gain_ramp);
        }
        v.gain = gain;
        v.gain_ramp_frames = gain_ramp;
        return;
    }
    for (usize f = 0; f < to_mix; ++f) {
        const f32 cur_pan = v.use_manual_pan ? v.pan : steady_pan;
        const f32 angle = (cur_pan + 1.0f) * (0.25f * std::numbers::pi_v<f32>);
        const f32 gl = v.gain * base_scale * std::cos(angle);
        const f32 gr = v.gain * base_scale * std::sin(angle);
        const usize src_off = (v.frame_cursor + f) * clip_ch;
        const usize dst_off = (static_cast<usize>(frames_done) + f) * channels;
        MixSampleFrameRt(out_interleaved, clip_pcm, src_off, dst_off, channels, clip_ch, gl, gr, v.gain * base_scale);
        detail::AdvanceRampRt(v.gain, v.target_gain, v.gain_step, v.gain_ramp_frames);
        detail::AdvanceRampRt(v.pan, v.target_pan, v.pan_step, v.pan_ramp_frames);
    }
}

constexpr f32 kQuarterPi = 0.25f * std::numbers::pi_v<f32>;
constexpr f32 kPitchUnityEpsilon = 1e-5f;

f32 SampleLinearRt(const f32* clip_pcm, u32 clip_ch, u32 ch_idx, usize idx0, usize idx1, f32 frac) noexcept {
    const f32 s0 = clip_pcm[idx0 * clip_ch + ch_idx];
    const f32 s1 = clip_pcm[idx1 * clip_ch + ch_idx];
    return s0 + (s1 - s0) * frac;
}

template <typename VoiceT>
void MixPitchedVoiceRt(VoiceT& v, f32* out_interleaved, const f32* clip_pcm, usize clip_frames, u32 frames,
                       u32 channels, u32 clip_ch, f32 base_scale, f32 steady_pan) noexcept {
    const f64 step = static_cast<f64>(v.pitch_ratio);
    for (u32 f = 0u; f < frames; ++f) {
        if (v.frame_cursor >= clip_frames) {
            if (!v.looping) {
                v.active = false;
                return;
            }
            v.frame_cursor %= clip_frames;
        }
        const usize idx0 = v.frame_cursor;
        usize idx1 = idx0;
        if (idx0 + 1u < clip_frames) {
            idx1 = idx0 + 1u;
        } else if (v.looping) {
            idx1 = 0u;
        }
        const f32 frac = static_cast<f32>(v.frame_frac);
        const f32 cur_pan = v.use_manual_pan ? v.pan : steady_pan;
        const f32 angle = (cur_pan + 1.0f) * kQuarterPi;
        const f32 gl = v.gain * base_scale * std::cos(angle);
        const f32 gr = v.gain * base_scale * std::sin(angle);
        const usize dst_off = static_cast<usize>(f) * channels;

        if (channels == 2u && clip_ch == 2u) {
            out_interleaved[dst_off] += SampleLinearRt(clip_pcm, clip_ch, 0u, idx0, idx1, frac) * gl;
            out_interleaved[dst_off + 1u] += SampleLinearRt(clip_pcm, clip_ch, 1u, idx0, idx1, frac) * gr;
        } else if (channels == 2u && clip_ch == 1u) {
            const f32 s = SampleLinearRt(clip_pcm, clip_ch, 0u, idx0, idx1, frac);
            out_interleaved[dst_off] += s * gl;
            out_interleaved[dst_off + 1u] += s * gr;
        } else {
            const f32 s = SampleLinearRt(clip_pcm, clip_ch, 0u, idx0, idx1, frac) * v.gain * base_scale;
            for (u32 c = 0u; c < channels; ++c) out_interleaved[dst_off + c] += s;
        }

        detail::AdvanceRampRt(v.gain, v.target_gain, v.gain_step, v.gain_ramp_frames);
        detail::AdvanceRampRt(v.pan, v.target_pan, v.pan_step, v.pan_ramp_frames);

        const f64 next_pos = static_cast<f64>(v.frame_cursor) + v.frame_frac + step;
        const auto whole = static_cast<usize>(next_pos);
        v.frame_cursor = whole;
        v.frame_frac = next_pos - static_cast<f64>(whole);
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
    const f32 steady_pan = v.use_manual_pan ? v.pan : detail::ComputeSpatialPan(v.pos, listener_pos, listener_right);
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

void MixSynthNodeRt(const AudioSynthNode& synth, MutSpan<f32> scratch, f32* out_interleaved, u32 frames, u32 channels,
                    u32 sample_rate) noexcept {
    if (synth.render_fn == nullptr) return;
    const usize max_scratch_frames = scratch.size() / channels;
    u32 offset = 0;
    while (offset < frames) {
        const u32 chunk = static_cast<u32>(std::min<usize>(max_scratch_frames, static_cast<usize>(frames - offset)));
        if (chunk == 0) break;
        std::memset(scratch.data(), 0, static_cast<usize>(chunk) * channels * sizeof(f32));
        synth.render_fn(synth.userdata, scratch.data(), chunk, channels, sample_rate);
        if (channels == 2u) {
            MixAddStereoSimd(out_interleaved + static_cast<usize>(offset) * 2u, scratch.data(), chunk, 1.0f, 1.0f);
        } else {
            const usize sc = static_cast<usize>(chunk) * channels;
            f32* dst = out_interleaved + static_cast<usize>(offset) * channels;
            for (usize i = 0; i < sc; ++i) dst[i] += scratch[i];
        }
        offset += chunk;
    }
}

void ApplyBusMixRt(f32* out_interleaved, usize total_samples, u32 channels, f32 master_bus,
                   bool downmix_mono) noexcept {
    if (downmix_mono && channels == 2u) {
        for (usize i = 0; i < total_samples; i += 2u) {
            const f32 mid = 0.5f * (out_interleaved[i] + out_interleaved[i + 1u]) * master_bus;
            out_interleaved[i] = mid;
            out_interleaved[i + 1u] = mid;
        }
    } else if (master_bus != 1.0f) {
        for (usize i = 0; i < total_samples; ++i) out_interleaved[i] *= master_bus;
    }
}

u32 CountAudibleFramesRt(const f32* out_interleaved, usize total_samples, u32 channels) noexcept {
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

    // Mix custom C-ABI AudioSynthNode using pre-allocated synth_scratch_ (zero heap allocations).
    if (m_has_synth) {
        MixSynthNodeRt(m_active_synth, m_synth_scratch, out_interleaved, frames, channels, m_sample_rate);
    }

    ApplyReverbRt(out_interleaved, frames, channels);

    const f32 master_bus = m_master_gain.load(std::memory_order_relaxed);
    const bool downmix_mono = m_mono.load(std::memory_order_relaxed);
    ApplyBusMixRt(out_interleaved, total_samples, channels, master_bus, downmix_mono);

    m_audible_frames.fetch_add(CountAudibleFramesRt(out_interleaved, total_samples, channels),
                               std::memory_order_release);
    m_rendered_frames.fetch_add(frames, std::memory_order_release);
}

} // namespace client
