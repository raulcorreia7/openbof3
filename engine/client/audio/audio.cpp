#include "audio_internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <platform/audio_device.hpp>

namespace client {

namespace {

constexpr usize kMinVoiceCapacity = 16u;
constexpr f32 kMaxVoiceRampDurationSec = 3600.0f;
constexpr f32 kMinVoicePitchRatio = 0.0625f;
constexpr f32 kMaxVoicePitchRatio = 8.0f;

u32 DurationToRampFrames(f32 duration_sec, u32 sample_rate) noexcept {
    if (duration_sec <= 0.0f || sample_rate == 0u) return 0u;
    const f64 frames = std::round(static_cast<f64>(duration_sec) * static_cast<f64>(sample_rate));
    return static_cast<u32>(std::clamp(frames, 0.0, static_cast<f64>(std::numeric_limits<i32>::max())));
}

void ConfigureRampRt(f32& value, f32& target, f32& step, u32& ramp_frames, f32 new_target, f32 duration_sec,
                     u32 sample_rate) noexcept {
    const u32 frames = DurationToRampFrames(duration_sec, sample_rate);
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

template <typename VoiceT, typename CmdT> void PlayVoiceCmdRt(MutSpan<VoiceT> voices, const CmdT& cmd) noexcept {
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
void AutoVolCmdRt(MutSpan<VoiceT> voices, const CmdT& cmd, u32 sample_rate) noexcept {
    for (VoiceT& v : voices) {
        if (!v.active || v.handle != cmd.handle) continue;
        ConfigureRampRt(v.gain, v.target_gain, v.gain_step, v.gain_ramp_frames, cmd.target_value, cmd.duration_sec,
                        sample_rate);
        return;
    }
}

template <typename VoiceT, typename CmdT>
void AutoPanCmdRt(MutSpan<VoiceT> voices, const CmdT& cmd, Vec3 listener_pos, Vec3 listener_right,
                  u32 sample_rate) noexcept {
    for (VoiceT& v : voices) {
        if (!v.active || v.handle != cmd.handle) continue;
        if (!v.use_manual_pan) {
            v.pan = detail::ComputeSpatialPan(v.pos, listener_pos, listener_right);
            v.use_manual_pan = true;
        }
        ConfigureRampRt(v.pan, v.target_pan, v.pan_step, v.pan_ramp_frames, cmd.target_value, cmd.duration_sec,
                        sample_rate);
        return;
    }
}

template <typename VoiceT, typename CmdT> void SetPitchRatioCmdRt(MutSpan<VoiceT> voices, const CmdT& cmd) noexcept {
    for (VoiceT& v : voices) {
        if (!v.active || v.handle != cmd.handle) continue;
        v.pitch_ratio = cmd.target_value;
        return;
    }
}

template <typename VoiceT, typename CmdT> void SetPanCmdRt(MutSpan<VoiceT> voices, const CmdT& cmd) noexcept {
    for (VoiceT& v : voices) {
        if (!v.active || v.handle != cmd.handle) continue;
        v.use_manual_pan = true;
        v.pan = cmd.target_value;
        v.target_pan = cmd.target_value;
        v.pan_step = 0.0f;
        v.pan_ramp_frames = 0u;
        return;
    }
}

} // namespace

SoundWorld::SoundWorld(u32 sample_rate, u32 channels, usize initial_voice_capacity, u32 max_block_frames)
    : m_fdn_reverb(core::MakeHeapBox<FdnReverbState>()), m_sample_rate(sample_rate), m_channels(channels) {
    m_voices.resize(std::max<usize>(initial_voice_capacity, kMinVoiceCapacity));
    const usize scratch_samples = static_cast<usize>(max_block_frames) * std::max<u32>(channels, 1u);
    m_synth_scratch.resize(scratch_samples, 0.0f);
}

SoundWorld::~SoundWorld() {
    CloseSdlStream();
}

VoiceHandle SoundWorld::AllocateVoiceHandle() noexcept {
    u32 id = m_next_voice_id.fetch_add(1u, std::memory_order_relaxed);
    if (id == 0u) id = m_next_voice_id.fetch_add(1u, std::memory_order_relaxed);
    return VoiceHandle{id};
}

bool SoundWorld::PlayClip(const AudioClip* clip, Vec3 world_pos, f32 gain, bool looping,
                          VoiceHandle* out_handle) noexcept {
    if (clip == nullptr || clip->pcm_interleaved.empty()) return false;
    const VoiceHandle handle = AllocateVoiceHandle();
    AudioCommand cmd{};
    cmd.kind = CmdKind::PlayVoice;
    cmd.handle = handle;
    cmd.clip = clip;
    cmd.pos = world_pos;
    cmd.gain = gain;
    cmd.looping = looping;
    if (!m_cmd_ring.Push(cmd)) return false;
    if (out_handle != nullptr) *out_handle = handle;
    return true;
}

VoiceHandle SoundWorld::PlayVoice(const AudioClip* clip, Vec3 world_pos, f32 gain, bool looping) noexcept {
    VoiceHandle handle{};
    if (!PlayClip(clip, world_pos, gain, looping, &handle)) return VoiceHandle{};
    return handle;
}

bool SoundWorld::SetVoiceAutoVol(VoiceHandle h, f32 target_gain, f32 duration_sec) noexcept {
    if (!h.Valid() || !std::isfinite(target_gain) || !std::isfinite(duration_sec)) return false;
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetVoiceAutoVol;
    cmd.handle = h;
    cmd.target_value = std::max(0.0f, target_gain);
    cmd.duration_sec = std::clamp(duration_sec, 0.0f, kMaxVoiceRampDurationSec);
    return m_cmd_ring.Push(cmd);
}

bool SoundWorld::SetVoiceAutoPan(VoiceHandle h, f32 target_pan, f32 duration_sec) noexcept {
    if (!h.Valid() || !std::isfinite(target_pan) || !std::isfinite(duration_sec)) return false;
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetVoiceAutoPan;
    cmd.handle = h;
    cmd.target_value = std::clamp(target_pan, -1.0f, 1.0f);
    cmd.duration_sec = std::clamp(duration_sec, 0.0f, kMaxVoiceRampDurationSec);
    return m_cmd_ring.Push(cmd);
}

bool SoundWorld::SetVoicePitchRatio(VoiceHandle h, f32 pitch_ratio) noexcept {
    if (!h.Valid() || !std::isfinite(pitch_ratio)) return false;
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetVoicePitchRatio;
    cmd.handle = h;
    cmd.target_value = std::clamp(pitch_ratio, kMinVoicePitchRatio, kMaxVoicePitchRatio);
    return m_cmd_ring.Push(cmd);
}

bool SoundWorld::SetVoicePan(VoiceHandle h, f32 pan) noexcept {
    if (!h.Valid() || !std::isfinite(pan)) return false;
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetVoicePan;
    cmd.handle = h;
    cmd.target_value = std::clamp(pan, -1.0f, 1.0f);
    return m_cmd_ring.Push(cmd);
}

void SoundWorld::SetReverbEnabled(bool enabled) noexcept {
    m_reverb_enabled.store(enabled, std::memory_order_release);
}

void SoundWorld::SetReverbMode(ReverbMode mode) noexcept {
    m_reverb_mode.store(mode, std::memory_order_release);
}

bool SoundWorld::SetListener(Vec3 position, Vec3 right_axis) noexcept {
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetListener;
    cmd.pos = position;
    cmd.right = right_axis;
    return m_cmd_ring.Push(cmd);
}

bool SoundWorld::AttachSynthNode(const AudioSynthNode& node) noexcept {
    if (node.abi_version != ENGINE_AUDIO_SYNTH_ABI_VERSION || node.struct_size < sizeof(AudioSynthNode) ||
        node.render_fn == nullptr) {
        return false;
    }
    AudioCommand cmd{};
    cmd.kind = CmdKind::AttachSynth;
    cmd.synth = node;
    return m_cmd_ring.Push(cmd);
}

bool SoundWorld::DetachSynthNode() noexcept {
    AudioCommand cmd{};
    cmd.kind = CmdKind::DetachSynth;
    return m_cmd_ring.Push(cmd);
}

void SoundWorld::SetBusMix(f32 master_gain, f32 sfx_gain, bool mono) noexcept {
    m_master_gain.store(std::clamp(master_gain, 0.0f, 2.0f), std::memory_order_relaxed);
    m_sfx_gain.store(std::clamp(sfx_gain, 0.0f, 2.0f), std::memory_order_relaxed);
    m_mono.store(mono, std::memory_order_relaxed);
}

void SoundWorld::DrainCommandsRt() noexcept {
    AudioCommand cmd{};
    while (m_cmd_ring.Pop(cmd)) {
        switch (cmd.kind) {
        case CmdKind::PlayVoice:
            PlayVoiceCmdRt(MutSpan<Voice>{m_voices}, cmd);
            break;
        case CmdKind::SetListener:
            m_listener_pos = cmd.pos;
            m_listener_right = cmd.right;
            break;
        case CmdKind::AttachSynth:
            m_active_synth = cmd.synth;
            m_has_synth = true;
            break;
        case CmdKind::DetachSynth:
            m_has_synth = false;
            m_active_synth = AudioSynthNode{};
            break;
        case CmdKind::SetVoiceAutoVol:
            AutoVolCmdRt(MutSpan<Voice>{m_voices}, cmd, m_sample_rate);
            break;
        case CmdKind::SetVoiceAutoPan:
            AutoPanCmdRt(MutSpan<Voice>{m_voices}, cmd, m_listener_pos, m_listener_right, m_sample_rate);
            break;
        case CmdKind::SetVoicePitchRatio:
            SetPitchRatioCmdRt(MutSpan<Voice>{m_voices}, cmd);
            break;
        case CmdKind::SetVoicePan:
            SetPanCmdRt(MutSpan<Voice>{m_voices}, cmd);
            break;
        }
    }
}

} // namespace client
