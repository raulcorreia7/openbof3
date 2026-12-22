#include <engine/client/audio.hpp>
#include <engine/core/profile.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

#if defined(__GNUC__) || defined(__clang__)
  #define ENGINE_RESTRICT __restrict__
#elif defined(_MSC_VER)
  #define ENGINE_RESTRICT __restrict
#else
  #define ENGINE_RESTRICT
#endif

namespace engine::audio {

namespace {

constexpr f32 kReverbWetMax = 0.35f;
constexpr f32 kReverbFeedback = 0.55f;
constexpr f32 kReverbDamp = 0.30f;
constexpr f32 kReverbOneMinusDamp = 1.0f - kReverbDamp;
constexpr f32 kReverbDenormEps = 1e-15f;
constexpr f32 kMinPanDistance = 1e-4f;
constexpr usize kReverbDelayL = 557u;
constexpr usize kReverbDelayR = 677u;
// Flushing LP state every 32 frames keeps decaying normal signals > 1e-32f (well above FLT_MIN ~1.17e-38f)
// while removing the denormal compare from the inner recurrence critical path.
constexpr usize kReverbDenormSubChunk = 32u;

// Projects a world-space offset onto the listener's stereo right axis in [-1, 1].
f32 compute_spatial_pan(Vec3 pos, Vec3 listener_pos, Vec3 listener_right) noexcept {
    const Vec3 rel = pos - listener_pos;
    const f32 dist = std::sqrt(rel.x * rel.x + rel.y * rel.y + rel.z * rel.z);
    return dist > kMinPanDistance
               ? std::clamp((rel.x * listener_right.x + rel.y * listener_right.y + rel.z * listener_right.z) / dist,
                            -1.0f, 1.0f)
               : 0.0f;
}

u32 duration_to_ramp_frames(f32 duration_sec, u32 sample_rate) noexcept {
    if (duration_sec <= 0.0f || sample_rate == 0u) return 0u;
    const f64 frames = std::round(static_cast<f64>(duration_sec) * static_cast<f64>(sample_rate));
    return static_cast<u32>(std::clamp(frames, 0.0, static_cast<f64>(std::numeric_limits<i32>::max())));
}

void configure_ramp_rt(f32& value, f32& target, f32& step, u32& ramp_frames, f32 new_target, f32 duration_sec,
                       u32 sample_rate) noexcept {
    const u32 frames = duration_to_ramp_frames(duration_sec, sample_rate);
    target = new_target;
    if (frames == 0u) {
        value = new_target;
        step = 0.0f;
        ramp_frames = 0u;
        return;
    }
    step = (new_target - value) / static_cast<f32>(frames);
    ramp_frames = frames;
}

void advance_ramp_rt(f32& value, f32 target, f32 step, u32& ramp_frames) noexcept {
    if (ramp_frames == 0u) return;
    --ramp_frames;
    value = (ramp_frames == 0u) ? target : (value + step);
}

template <typename VoiceT, typename CmdT> void play_voice_cmd_rt(MutSpan<VoiceT> voices, const CmdT& cmd) noexcept {
    for (VoiceT& v : voices) {
        if (v.active) continue;
        v = VoiceT{};
        v.active = true;
        v.looping = cmd.looping;
        v.handle = cmd.handle;
        v.clip = cmd.clip;
        v.frame_cursor = 0;
        v.pos = cmd.pos;
        v.gain = cmd.gain;
        v.target_gain = cmd.gain;
        return;
    }
}

template <typename VoiceT, typename CmdT>
void auto_vol_cmd_rt(MutSpan<VoiceT> voices, const CmdT& cmd, u32 sample_rate) noexcept {
    for (VoiceT& v : voices) {
        if (!v.active || v.handle != cmd.handle) continue;
        configure_ramp_rt(v.gain, v.target_gain, v.gain_step, v.gain_ramp_frames, cmd.target_value, cmd.duration_sec,
                          sample_rate);
        return;
    }
}

template <typename VoiceT, typename CmdT>
void auto_pan_cmd_rt(MutSpan<VoiceT> voices, const CmdT& cmd, Vec3 listener_pos, Vec3 listener_right,
                     u32 sample_rate) noexcept {
    for (VoiceT& v : voices) {
        if (!v.active || v.handle != cmd.handle) continue;
        if (!v.use_manual_pan) {
            v.pan = compute_spatial_pan(v.pos, listener_pos, listener_right);
            v.use_manual_pan = true;
        }
        configure_ramp_rt(v.pan, v.target_pan, v.pan_step, v.pan_ramp_frames, cmd.target_value, cmd.duration_sec,
                          sample_rate);
        return;
    }
}

f32 step_wet_rt(f32 wet, f32 wet_target, f32 wet_step) noexcept {
    if (wet < wet_target) return std::min(wet_target, wet + wet_step);
    if (wet > wet_target) return std::max(wet_target, wet - wet_step);
    return wet;
}

f32 flush_reverb_denorm_rt(f32 lp) noexcept {
    return near_zero(lp, kReverbDenormEps) ? 0.0f : lp;
}

template <bool Ramping>
void mix_reverb_stereo_chunk_rt(f32* ENGINE_RESTRICT out, const f32* ENGINE_RESTRICT read_l,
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
            if constexpr (Ramping) cur_wet = step_wet_rt(cur_wet, wet_target, wet_step);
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
        cur_lp_l = flush_reverb_denorm_rt(cur_lp_l);
        cur_lp_r = flush_reverb_denorm_rt(cur_lp_r);
        offset = end;
    }
    wet = cur_wet;
    lp_l = cur_lp_l;
    lp_r = cur_lp_r;
    if constexpr (Ramping) {
        if (offset < frames) {
            mix_reverb_stereo_chunk_rt<false>(out + offset * 2u, read_l + offset, read_r + offset, write_l + offset,
                                              write_r + offset, frames - offset, dry_feed, wet_target, wet_step, wet,
                                              lp_l, lp_r);
        }
    }
}

void mix_reverb_generic_chunk_rt(f32* ENGINE_RESTRICT out, const f32* ENGINE_RESTRICT read_l,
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
            if (!steady) cur_wet = step_wet_rt(cur_wet, wet_target, wet_step);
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
        cur_lp_l = flush_reverb_denorm_rt(cur_lp_l);
        cur_lp_r = flush_reverb_denorm_rt(cur_lp_r);
        offset = end;
    }
    wet = cur_wet;
    lp_l = cur_lp_l;
    lp_r = cur_lp_r;
}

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
            advance_ramp_rt(gain, target_gain, gain_step, gain_ramp);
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
        advance_ramp_rt(v.gain, v.target_gain, v.gain_step, v.gain_ramp_frames);
        advance_ramp_rt(v.pan, v.target_pan, v.pan_step, v.pan_ramp_frames);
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
    const f32 steady_pan = v.use_manual_pan ? v.pan : compute_spatial_pan(v.pos, listener_pos, listener_right);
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

AudioEngine::AudioEngine(u32 sample_rate, u32 channels, usize initial_voice_capacity, u32 max_block_frames)
    : sample_rate_(sample_rate), channels_(channels) {
    voices_.resize(std::max<usize>(initial_voice_capacity, 16u));
    const usize scratch_samples = static_cast<usize>(max_block_frames) * std::max<u32>(channels, 1u);
    synth_scratch_.resize(scratch_samples, 0.0f);
    sdl_callback_scratch_.resize(scratch_samples, 0.0f);
}

AudioEngine::~AudioEngine() {
    close_sdl_stream();
}

VoiceHandle AudioEngine::allocate_voice_handle() noexcept {
    u32 id = next_voice_id_.fetch_add(1u, std::memory_order_relaxed);
    if (id == 0u) id = next_voice_id_.fetch_add(1u, std::memory_order_relaxed);
    return VoiceHandle{id};
}

bool AudioEngine::play_clip(const AudioClip* clip, Vec3 world_pos, f32 gain, bool looping,
                            VoiceHandle* out_handle) noexcept {
    if (clip == nullptr || clip->pcm_interleaved.empty()) return false;
    const VoiceHandle handle = allocate_voice_handle();
    AudioCommand cmd{};
    cmd.kind = CmdKind::PlayVoice;
    cmd.handle = handle;
    cmd.clip = clip;
    cmd.pos = world_pos;
    cmd.gain = gain;
    cmd.looping = looping;
    if (!cmd_ring_.push(cmd)) return false;
    if (out_handle != nullptr) *out_handle = handle;
    return true;
}

VoiceHandle AudioEngine::play_voice(const AudioClip* clip, Vec3 world_pos, f32 gain, bool looping) noexcept {
    VoiceHandle handle{};
    if (!play_clip(clip, world_pos, gain, looping, &handle)) return VoiceHandle{};
    return handle;
}

bool AudioEngine::set_voice_auto_vol(VoiceHandle h, f32 target_gain, f32 duration_sec) noexcept {
    if (!h.valid() || !std::isfinite(target_gain) || !std::isfinite(duration_sec)) return false;
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetVoiceAutoVol;
    cmd.handle = h;
    cmd.target_value = std::max(0.0f, target_gain);
    cmd.duration_sec = std::clamp(duration_sec, 0.0f, 3600.0f);
    return cmd_ring_.push(cmd);
}

bool AudioEngine::set_voice_auto_pan(VoiceHandle h, f32 target_pan, f32 duration_sec) noexcept {
    if (!h.valid() || !std::isfinite(target_pan) || !std::isfinite(duration_sec)) return false;
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetVoiceAutoPan;
    cmd.handle = h;
    cmd.target_value = std::clamp(target_pan, -1.0f, 1.0f);
    cmd.duration_sec = std::clamp(duration_sec, 0.0f, 3600.0f);
    return cmd_ring_.push(cmd);
}

void AudioEngine::set_reverb_enabled(bool enabled) noexcept {
    reverb_enabled_.store(enabled, std::memory_order_release);
}

bool AudioEngine::set_listener(Vec3 position, Vec3 right_axis) noexcept {
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetListener;
    cmd.pos = position;
    cmd.right = right_axis;
    return cmd_ring_.push(cmd);
}

bool AudioEngine::attach_synth_node(const AudioSynthNode& node) noexcept {
    if (node.abi_version != ENGINE_AUDIO_SYNTH_ABI_VERSION || node.struct_size < sizeof(AudioSynthNode) ||
        node.render_fn == nullptr) {
        return false;
    }
    AudioCommand cmd{};
    cmd.kind = CmdKind::AttachSynth;
    cmd.synth = node;
    return cmd_ring_.push(cmd);
}

bool AudioEngine::detach_synth_node() noexcept {
    AudioCommand cmd{};
    cmd.kind = CmdKind::DetachSynth;
    return cmd_ring_.push(cmd);
}

void AudioEngine::set_bus_mix(f32 master_gain, f32 sfx_gain, bool mono) noexcept {
    master_gain_.store(std::clamp(master_gain, 0.0f, 2.0f), std::memory_order_relaxed);
    sfx_gain_.store(std::clamp(sfx_gain, 0.0f, 2.0f), std::memory_order_relaxed);
    mono_.store(mono, std::memory_order_relaxed);
}

void AudioEngine::drain_commands_rt() noexcept {
    AudioCommand cmd{};
    while (cmd_ring_.pop(cmd)) {
        switch (cmd.kind) {
        case CmdKind::PlayVoice:
            play_voice_cmd_rt(MutSpan<Voice>{voices_}, cmd);
            break;
        case CmdKind::SetListener:
            listener_pos_ = cmd.pos;
            listener_right_ = cmd.right;
            break;
        case CmdKind::AttachSynth:
            active_synth_ = cmd.synth;
            has_synth_ = true;
            break;
        case CmdKind::DetachSynth:
            has_synth_ = false;
            active_synth_ = AudioSynthNode{};
            break;
        case CmdKind::SetVoiceAutoVol:
            auto_vol_cmd_rt(MutSpan<Voice>{voices_}, cmd, sample_rate_);
            break;
        case CmdKind::SetVoiceAutoPan:
            auto_pan_cmd_rt(MutSpan<Voice>{voices_}, cmd, listener_pos_, listener_right_, sample_rate_);
            break;
        }
    }
}

void AudioEngine::apply_reverb_rt(f32* out_interleaved, u32 frames, u32 channels) noexcept {
    // Stereo damped feedback comb delay lines with mutually prime taps (~11.6 ms L, ~14.1 ms R at 48 kHz).
    constexpr usize kMask = kReverbDelayFrames - 1u;
    static_assert((kReverbDelayFrames & kMask) == 0u && kReverbDelayL < kReverbDelayFrames &&
                  kReverbDelayR < kReverbDelayFrames);

    const bool enabled = reverb_enabled_.load(std::memory_order_acquire);
    if (!enabled && !reverb_.active) return;
    if (enabled) reverb_.active = true;

    const f32 ramp_frames = std::max(1.0f, static_cast<f32>(sample_rate_) * 0.01f);
    const f32 wet_step = kReverbWetMax / ramp_frames;
    const f32 wet_target = enabled ? kReverbWetMax : 0.0f;
    const f32 dry_feed = enabled ? 1.0f : 0.0f;

    f32* delay_l = reverb_.delay_l.data();
    f32* delay_r = reverb_.delay_r.data();
    usize cursor = reverb_.cursor;
    f32 lp_l = reverb_.lp_l;
    f32 lp_r = reverb_.lp_r;
    f32 wet = reverb_.wet;
    usize remaining = frames;
    f32* out = out_interleaved;

    while (remaining > 0u) {
        const usize read_l = (cursor + kReverbDelayFrames - kReverbDelayL) & kMask;
        const usize read_r = (cursor + kReverbDelayFrames - kReverbDelayR) & kMask;
        // Capping chunk at kReverbDelayL guarantees disjoint read/write spans with zero modulo indexing.
        usize chunk = std::min(remaining, kReverbDelayL);
        chunk = std::min(chunk, kReverbDelayFrames - cursor);
        chunk = std::min(chunk, kReverbDelayFrames - read_l);
        chunk = std::min(chunk, kReverbDelayFrames - read_r);

        if (channels == 2u) {
            if (wet == wet_target) {
                mix_reverb_stereo_chunk_rt<false>(out, delay_l + read_l, delay_r + read_r, delay_l + cursor,
                                                  delay_r + cursor, chunk, dry_feed, wet_target, wet_step, wet, lp_l,
                                                  lp_r);
            } else {
                mix_reverb_stereo_chunk_rt<true>(out, delay_l + read_l, delay_r + read_r, delay_l + cursor,
                                                 delay_r + cursor, chunk, dry_feed, wet_target, wet_step, wet, lp_l,
                                                 lp_r);
            }
        } else {
            mix_reverb_generic_chunk_rt(out, delay_l + read_l, delay_r + read_r, delay_l + cursor, delay_r + cursor,
                                        chunk, channels, dry_feed, wet_target, wet_step, wet, lp_l, lp_r);
        }

        cursor = (cursor + chunk) & kMask;
        out += chunk * channels;
        remaining -= chunk;
    }

    reverb_.cursor = cursor;
    reverb_.lp_l = lp_l;
    reverb_.lp_r = lp_r;
    reverb_.wet = wet;

    if (!enabled && wet <= 0.0f) {
        reverb_.delay_l.fill(0.0f);
        reverb_.delay_r.fill(0.0f);
        reverb_.lp_l = 0.0f;
        reverb_.lp_r = 0.0f;
        reverb_.cursor = 0u;
        reverb_.wet = 0.0f;
        reverb_.active = false;
    }
}

void AudioEngine::render_audio_frames(f32* out_interleaved, u32 frames, u32 channels) noexcept {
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

} // namespace engine::audio
