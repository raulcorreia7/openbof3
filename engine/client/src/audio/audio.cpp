#include <engine/client/audio.hpp>
#include <engine/core/profile.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace engine::audio {

namespace {

// Projects a world-space offset onto the listener's stereo right axis in [-1, 1].
f32 compute_spatial_pan(Vec3 pos, Vec3 listener_pos, Vec3 listener_right) noexcept {
    const Vec3 rel = pos - listener_pos;
    const f32 dist = std::sqrt(rel.x * rel.x + rel.y * rel.y + rel.z * rel.z);
    return dist > 1e-4f
               ? std::clamp((rel.x * listener_right.x + rel.y * listener_right.y + rel.z * listener_right.z) / dist,
                            -1.0f, 1.0f)
               : 0.0f;
}

u32 duration_to_ramp_frames(f32 duration_sec, u32 sample_rate) noexcept {
    if (duration_sec <= 0.0f || sample_rate == 0u) return 0u;
    const f64 frames = std::round(static_cast<f64>(duration_sec) * static_cast<f64>(sample_rate));
    return static_cast<u32>(std::clamp(frames, 0.0, static_cast<f64>(u32{0x7FFFFFFFu})));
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
        case CmdKind::PlayVoice: {
            for (Voice& v : voices_) {
                if (!v.active) {
                    v = Voice{};
                    v.active = true;
                    v.looping = cmd.looping;
                    v.handle = cmd.handle;
                    v.clip = cmd.clip;
                    v.frame_cursor = 0;
                    v.pos = cmd.pos;
                    v.gain = cmd.gain;
                    v.target_gain = cmd.gain;
                    break;
                }
            }
            break;
        }
        case CmdKind::SetListener: {
            listener_pos_ = cmd.pos;
            listener_right_ = cmd.right;
            break;
        }
        case CmdKind::AttachSynth: {
            active_synth_ = cmd.synth;
            has_synth_ = true;
            break;
        }
        case CmdKind::DetachSynth: {
            has_synth_ = false;
            active_synth_ = AudioSynthNode{};
            break;
        }
        case CmdKind::SetVoiceAutoVol: {
            for (Voice& v : voices_) {
                if (!v.active || v.handle != cmd.handle) continue;
                const u32 ramp_frames = duration_to_ramp_frames(cmd.duration_sec, sample_rate_);
                v.target_gain = cmd.target_value;
                if (ramp_frames == 0u) {
                    v.gain = cmd.target_value;
                    v.gain_step = 0.0f;
                    v.gain_ramp_frames = 0u;
                } else {
                    v.gain_step = (cmd.target_value - v.gain) / static_cast<f32>(ramp_frames);
                    v.gain_ramp_frames = ramp_frames;
                }
                break;
            }
            break;
        }
        case CmdKind::SetVoiceAutoPan: {
            for (Voice& v : voices_) {
                if (!v.active || v.handle != cmd.handle) continue;
                if (!v.use_manual_pan) {
                    v.pan = compute_spatial_pan(v.pos, listener_pos_, listener_right_);
                    v.use_manual_pan = true;
                }
                const u32 ramp_frames = duration_to_ramp_frames(cmd.duration_sec, sample_rate_);
                v.target_pan = cmd.target_value;
                if (ramp_frames == 0u) {
                    v.pan = cmd.target_value;
                    v.pan_step = 0.0f;
                    v.pan_ramp_frames = 0u;
                } else {
                    v.pan_step = (cmd.target_value - v.pan) / static_cast<f32>(ramp_frames);
                    v.pan_ramp_frames = ramp_frames;
                }
                break;
            }
            break;
        }
        }
    }
}

void AudioEngine::apply_reverb_rt(f32* out_interleaved, u32 frames, u32 channels) noexcept {
    // Stereo damped feedback comb delay lines with mutually prime taps (~11.6 ms L, ~14.1 ms R at 48 kHz).
    constexpr f32 kWetMax = 0.35f;
    constexpr f32 kFeedback = 0.55f;
    constexpr f32 kDamp = 0.30f;
    constexpr usize kDelayL = 557u;
    constexpr usize kDelayR = 677u;
    constexpr usize kMask = kReverbDelayFrames - 1u;
    static_assert((kReverbDelayFrames & kMask) == 0u && kDelayL < kReverbDelayFrames && kDelayR < kReverbDelayFrames);

    const bool enabled = reverb_enabled_.load(std::memory_order_acquire);
    if (!enabled && !reverb_.active) return;
    if (enabled) reverb_.active = true;

    const f32 ramp_frames = std::max(1.0f, static_cast<f32>(sample_rate_) * 0.01f);
    const f32 wet_step = kWetMax / ramp_frames;
    const f32 wet_target = enabled ? kWetMax : 0.0f;

    for (u32 f = 0; f < frames; ++f) {
        if (reverb_.wet < wet_target) {
            reverb_.wet = std::min(wet_target, reverb_.wet + wet_step);
        } else if (reverb_.wet > wet_target) {
            reverb_.wet = std::max(wet_target, reverb_.wet - wet_step);
        }

        const usize idx = reverb_.cursor;
        const f32 delayed_l = reverb_.delay_l[(idx + kReverbDelayFrames - kDelayL) & kMask];
        const f32 delayed_r = reverb_.delay_r[(idx + kReverbDelayFrames - kDelayR) & kMask];

        reverb_.lp_l = delayed_l * (1.0f - kDamp) + reverb_.lp_l * kDamp;
        reverb_.lp_r = delayed_r * (1.0f - kDamp) + reverb_.lp_r * kDamp;
        if (std::abs(reverb_.lp_l) < 1e-15f) reverb_.lp_l = 0.0f;
        if (std::abs(reverb_.lp_r) < 1e-15f) reverb_.lp_r = 0.0f;

        if (channels == 2u) {
            const usize off = static_cast<usize>(f) * 2u;
            const f32 dry_l = out_interleaved[off];
            const f32 dry_r = out_interleaved[off + 1u];
            reverb_.delay_l[idx] = (enabled ? dry_l : 0.0f) + reverb_.lp_l * kFeedback;
            reverb_.delay_r[idx] = (enabled ? dry_r : 0.0f) + reverb_.lp_r * kFeedback;
            out_interleaved[off] = dry_l + delayed_l * reverb_.wet;
            out_interleaved[off + 1u] = dry_r + delayed_r * reverb_.wet;
        } else {
            const usize off = static_cast<usize>(f) * channels;
            const f32 dry = out_interleaved[off];
            reverb_.delay_l[idx] = (enabled ? dry : 0.0f) + reverb_.lp_l * kFeedback;
            reverb_.delay_r[idx] = (enabled ? dry : 0.0f) + reverb_.lp_r * kFeedback;
            const f32 wet_mono = 0.5f * (delayed_l + delayed_r) * reverb_.wet;
            for (u32 c = 0; c < channels; ++c) out_interleaved[off + c] += wet_mono;
        }

        reverb_.cursor = (idx + 1u) & kMask;
    }

    if (!enabled && reverb_.wet <= 0.0f) {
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
        if (!v.active || v.clip == nullptr || v.clip->channels == 0) continue;

        const usize clip_frames = v.clip->pcm_interleaved.size() / v.clip->channels;
        if (clip_frames == 0) {
            v.active = false;
            continue;
        }

        const Vec3 rel = v.pos - listener_pos_;
        const f32 dist = std::sqrt(rel.x * rel.x + rel.y * rel.y + rel.z * rel.z);
        const f32 atten = 1.0f / (1.0f + 0.1f * dist);
        const f32 base_scale = sfx_bus * atten;
        const bool ramping = v.gain_ramp_frames > 0u || v.pan_ramp_frames > 0u;

        // Constant-power stereo pan law (cos/sin, zero -3 dB center dip).
        const f32 steady_pan = v.use_manual_pan ? v.pan : compute_spatial_pan(v.pos, listener_pos_, listener_right_);
        const f32 steady_angle = (steady_pan + 1.0f) * (0.25f * std::numbers::pi_v<f32>);
        const f32 steady_gain_l = v.gain * base_scale * std::cos(steady_angle);
        const f32 steady_gain_r = v.gain * base_scale * std::sin(steady_angle);

        u32 frames_done = 0;
        while (frames_done < frames) {
            const usize avail = clip_frames - v.frame_cursor;
            const usize to_mix = std::min<usize>(avail, static_cast<usize>(frames - frames_done));
            if (!ramping) {
                if (channels == 2 && v.clip->channels == 2) {
                    mix_add_stereo_simd(out_interleaved + static_cast<usize>(frames_done) * 2u,
                                        v.clip->pcm_interleaved.data() + v.frame_cursor * 2u, to_mix, steady_gain_l,
                                        steady_gain_r);
                } else if (channels == 2 && v.clip->channels == 1) {
                    const f32* src = v.clip->pcm_interleaved.data() + v.frame_cursor;
                    f32* dst = out_interleaved + static_cast<usize>(frames_done) * 2u;
                    for (usize f = 0; f < to_mix; ++f) {
                        const f32 s = src[f];
                        dst[f * 2u] += s * steady_gain_l;
                        dst[f * 2u + 1u] += s * steady_gain_r;
                    }
                } else {
                    for (usize f = 0; f < to_mix; ++f) {
                        const f32 s = v.clip->pcm_interleaved[(v.frame_cursor + f) * v.clip->channels];
                        for (u32 c = 0; c < channels; ++c) {
                            out_interleaved[(static_cast<usize>(frames_done) + f) * channels + c] +=
                                s * v.gain * base_scale;
                        }
                    }
                }
            } else {
                const f32* clip_pcm = v.clip->pcm_interleaved.data();
                const u32 clip_ch = v.clip->channels;
                for (usize f = 0; f < to_mix; ++f) {
                    const f32 cur_pan = v.use_manual_pan ? v.pan : steady_pan;
                    const f32 angle = (cur_pan + 1.0f) * (0.25f * std::numbers::pi_v<f32>);
                    const f32 gl = v.gain * base_scale * std::cos(angle);
                    const f32 gr = v.gain * base_scale * std::sin(angle);
                    const usize src_off = (v.frame_cursor + f) * clip_ch;
                    const usize dst_off = (static_cast<usize>(frames_done) + f) * channels;

                    if (channels == 2u && clip_ch == 2u) {
                        out_interleaved[dst_off] += clip_pcm[src_off] * gl;
                        out_interleaved[dst_off + 1u] += clip_pcm[src_off + 1u] * gr;
                    } else if (channels == 2u && clip_ch == 1u) {
                        const f32 s = clip_pcm[src_off];
                        out_interleaved[dst_off] += s * gl;
                        out_interleaved[dst_off + 1u] += s * gr;
                    } else {
                        const f32 s = clip_pcm[src_off];
                        for (u32 c = 0; c < channels; ++c) {
                            out_interleaved[dst_off + c] += s * v.gain * base_scale;
                        }
                    }

                    if (v.gain_ramp_frames > 0u) {
                        --v.gain_ramp_frames;
                        v.gain = (v.gain_ramp_frames == 0u) ? v.target_gain : (v.gain + v.gain_step);
                    }
                    if (v.pan_ramp_frames > 0u) {
                        --v.pan_ramp_frames;
                        v.pan = (v.pan_ramp_frames == 0u) ? v.target_pan : (v.pan + v.pan_step);
                    }
                }
            }

            v.frame_cursor += to_mix;
            frames_done += static_cast<u32>(to_mix);
            if (v.frame_cursor >= clip_frames) {
                if (v.looping) {
                    v.frame_cursor = 0;
                } else {
                    v.active = false;
                    break;
                }
            }
        }
    }

    // Mix custom C-ABI AudioSynthNode using pre-allocated synth_scratch_ (zero heap allocations).
    if (has_synth_ && active_synth_.render_fn != nullptr) {
        const usize max_scratch_frames = synth_scratch_.size() / channels;
        u32 offset = 0;
        while (offset < frames) {
            const u32 chunk =
                static_cast<u32>(std::min<usize>(max_scratch_frames, static_cast<usize>(frames - offset)));
            if (chunk == 0) break;
            std::memset(synth_scratch_.data(), 0, static_cast<usize>(chunk) * channels * sizeof(f32));
            active_synth_.render_fn(active_synth_.userdata, synth_scratch_.data(), chunk, channels, sample_rate_);
            if (channels == 2) {
                mix_add_stereo_simd(out_interleaved + static_cast<usize>(offset) * 2u, synth_scratch_.data(), chunk,
                                    1.0f, 1.0f);
            } else {
                const usize sc = static_cast<usize>(chunk) * channels;
                for (usize i = 0; i < sc; ++i) {
                    out_interleaved[static_cast<usize>(offset) * channels + i] += synth_scratch_[i];
                }
            }
            offset += chunk;
        }
    }

    apply_reverb_rt(out_interleaved, frames, channels);

    const f32 master_bus = master_gain_.load(std::memory_order_relaxed);
    const bool downmix_mono = mono_.load(std::memory_order_relaxed);
    if (downmix_mono && channels == 2u) {
        for (usize i = 0; i < total_samples; i += 2u) {
            const f32 mid = 0.5f * (out_interleaved[i] + out_interleaved[i + 1u]) * master_bus;
            out_interleaved[i] = mid;
            out_interleaved[i + 1u] = mid;
        }
    } else if (master_bus != 1.0f) {
        for (usize i = 0; i < total_samples; ++i) out_interleaved[i] *= master_bus;
    }

    u32 audible = 0;
    for (usize i = 0; i < total_samples; i += channels) {
        for (u32 c = 0; c < channels; ++c) {
            if (std::abs(out_interleaved[i + c]) <= 1e-5f) continue;
            ++audible;
            break;
        }
    }
    audible_frames_.fetch_add(audible, std::memory_order_release);
    rendered_frames_.fetch_add(frames, std::memory_order_release);
}

} // namespace engine::audio
