#include "audio_internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace audio {

namespace {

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
            v.pan = detail::compute_spatial_pan(v.pos, listener_pos, listener_right);
            v.use_manual_pan = true;
        }
        configure_ramp_rt(v.pan, v.target_pan, v.pan_step, v.pan_ramp_frames, cmd.target_value, cmd.duration_sec,
                          sample_rate);
        return;
    }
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

} // namespace audio
