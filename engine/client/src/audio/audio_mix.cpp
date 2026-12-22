#include <engine/base/profile.hpp>

#include "audio_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace client {

namespace {

void mix_steady_chunk_rt(f32* out_interleaved, const f32* clip_pcm, u32 channels, u32 clip_ch, usize frame_cursor,
                         u32 frames_done, usize to_mix, f32 gain, f32 base_scale, f32 gain_l, f32 gain_r) noexcept {
    if (channels == 2u && clip_ch == 2u) {
        mix_add_stereo_simd(out_interleaved + static_cast<usize>(frames_done) * 2u, clip_pcm + frame_cursor * 2u,
                            to_mix, gain_l, gain_r);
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

void mix_sample_frame_rt(f32* out_interleaved, const f32* clip_pcm, usize src_off, usize dst_off, u32 channels,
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
void mix_ramping_chunk_rt(VoiceT& v, f32* out_interleaved, const f32* clip_pcm, u32 channels, u32 clip_ch,
                          u32 frames_done, usize to_mix, f32 base_scale, f32 steady_pan) noexcept {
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
            mix_sample_frame_rt(out_interleaved, clip_pcm, src_off, dst_off, channels, clip_ch, gain * pan_l,
                                gain * pan_r, gain * base_scale);
            audio_detail::advance_ramp_rt(gain, target_gain, gain_step, gain_ramp);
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
        mix_sample_frame_rt(out_interleaved, clip_pcm, src_off, dst_off, channels, clip_ch, gl, gr,
                            v.gain * base_scale);
        audio_detail::advance_ramp_rt(v.gain, v.target_gain, v.gain_step, v.gain_ramp_frames);
        audio_detail::advance_ramp_rt(v.pan, v.target_pan, v.pan_step, v.pan_ramp_frames);
    }
}

template <typename VoiceT>
void mix_voice_rt(VoiceT& v, f32* out_interleaved, u32 frames, u32 channels, f32 sfx_bus, Vec3 listener_pos,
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
    const bool ramping = v.gain_ramp_frames > 0u || v.pan_ramp_frames > 0u;

    // Constant-power stereo pan law (cos/sin, zero -3 dB center dip).
    const f32 steady_pan =
        v.use_manual_pan ? v.pan : audio_detail::compute_spatial_pan(v.pos, listener_pos, listener_right);
    const f32 steady_angle = (steady_pan + 1.0f) * (0.25f * std::numbers::pi_v<f32>);
    const f32 steady_gain_l = v.gain * base_scale * std::cos(steady_angle);
    const f32 steady_gain_r = v.gain * base_scale * std::sin(steady_angle);
    const f32* clip_pcm = v.clip->pcm_interleaved.data();

    u32 frames_done = 0;
    while (frames_done < frames) {
        const usize avail = clip_frames - v.frame_cursor;
        const usize to_mix = std::min<usize>(avail, static_cast<usize>(frames - frames_done));
        if (!ramping) {
            mix_steady_chunk_rt(out_interleaved, clip_pcm, channels, clip_ch, v.frame_cursor, frames_done, to_mix,
                                v.gain, base_scale, steady_gain_l, steady_gain_r);
        } else {
            mix_ramping_chunk_rt(v, out_interleaved, clip_pcm, channels, clip_ch, frames_done, to_mix, base_scale,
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

void mix_synth_node_rt(const AudioSynthNode& synth, MutSpan<f32> scratch, f32* out_interleaved, u32 frames,
                       u32 channels, u32 sample_rate) noexcept {
    if (synth.render_fn == nullptr) return;
    const usize max_scratch_frames = scratch.size() / channels;
    u32 offset = 0;
    while (offset < frames) {
        const u32 chunk = static_cast<u32>(std::min<usize>(max_scratch_frames, static_cast<usize>(frames - offset)));
        if (chunk == 0) break;
        std::memset(scratch.data(), 0, static_cast<usize>(chunk) * channels * sizeof(f32));
        synth.render_fn(synth.userdata, scratch.data(), chunk, channels, sample_rate);
        if (channels == 2u) {
            mix_add_stereo_simd(out_interleaved + static_cast<usize>(offset) * 2u, scratch.data(), chunk, 1.0f, 1.0f);
        } else {
            const usize sc = static_cast<usize>(chunk) * channels;
            f32* dst = out_interleaved + static_cast<usize>(offset) * channels;
            for (usize i = 0; i < sc; ++i) dst[i] += scratch[i];
        }
        offset += chunk;
    }
}

void apply_bus_mix_rt(f32* out_interleaved, usize total_samples, u32 channels, f32 master_bus,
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

u32 count_audible_frames_rt(const f32* out_interleaved, usize total_samples, u32 channels) noexcept {
    u32 audible = 0;
    for (usize i = 0; i < total_samples; i += channels) {
        for (u32 c = 0; c < channels; ++c) {
            if (near_zero(out_interleaved[i + c])) continue;
            ++audible;
            break;
        }
    }
    return audible;
}

} // namespace

void SoundWorld::render_audio_frames(f32* out_interleaved, u32 frames, u32 channels) noexcept {
    ENGINE_PROFILE_ZONE_NAMED("audio_render_frames");
    if (out_interleaved == nullptr || frames == 0 || channels == 0) return;

    drain_commands_rt();

    const usize total_samples = static_cast<usize>(frames) * channels;
    std::memset(out_interleaved, 0, total_samples * sizeof(f32));

    const f32 sfx_bus = sfx_gain_.load(std::memory_order_relaxed);
    for (Voice& v : voices_) {
        mix_voice_rt(v, out_interleaved, frames, channels, sfx_bus, listener_pos_, listener_right_);
    }

    // Mix custom C-ABI AudioSynthNode using pre-allocated synth_scratch_ (zero heap allocations).
    if (has_synth_) {
        mix_synth_node_rt(active_synth_, synth_scratch_, out_interleaved, frames, channels, sample_rate_);
    }

    apply_reverb_rt(out_interleaved, frames, channels);

    const f32 master_bus = master_gain_.load(std::memory_order_relaxed);
    const bool downmix_mono = mono_.load(std::memory_order_relaxed);
    apply_bus_mix_rt(out_interleaved, total_samples, channels, master_bus, downmix_mono);

    audible_frames_.fetch_add(count_audible_frames_rt(out_interleaved, total_samples, channels),
                              std::memory_order_release);
    rendered_frames_.fetch_add(frames, std::memory_order_release);
}

} // namespace client
