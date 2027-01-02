#include <engine/platform/sdl/audio_device.hpp>
#include <engine/sim/rewind.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace client {

namespace {

constexpr usize kMinVoiceCapacity = 16u;
constexpr f32 kMaxVoiceRampDurationSec = 3600.0f;
constexpr f32 kMinVoicePitchRatio = 0.0625f;
constexpr f32 kMaxVoicePitchRatio = 8.0f;
constexpr f32 kMaxBusGain = 2.0f;

[[nodiscard]] bool SameSynthIdentityRt(const AudioSynthNode& a, const AudioSynthNode& b) noexcept {
    const bool a_has_id = a.node_id != nullptr && a.node_id[0] != '\0';
    const bool b_has_id = b.node_id != nullptr && b.node_id[0] != '\0';
    if (a_has_id && b_has_id) return std::strcmp(a.node_id, b.node_id) == 0;
    return !a_has_id && !b_has_id && a.render_fn == b.render_fn && a.userdata == b.userdata;
}

template <typename SlotT, usize N>
[[nodiscard]] u32 CountActiveSynthBusesRt(const std::array<SlotT, N>& buses) noexcept {
    u32 count = 0u;
    for (const SlotT& slot : buses) {
        if (slot.active) ++count;
    }
    return count;
}

template <typename SlotT, usize N, typename CmdT>
void AttachSynthCmdRt(std::array<SlotT, N>& buses, const CmdT& cmd) noexcept {
    for (SlotT& slot : buses) {
        if (slot.active && SameSynthIdentityRt(slot.node, cmd.synth)) {
            slot.handle = cmd.bus_handle;
            slot.node = cmd.synth;
            slot.role = cmd.role;
            slot.gain = cmd.gain;
            return;
        }
    }
    for (SlotT& slot : buses) {
        if (slot.active) continue;
        slot.active = true;
        slot.handle = cmd.bus_handle;
        slot.node = cmd.synth;
        slot.role = cmd.role;
        slot.gain = cmd.gain;
        return;
    }
}

template <typename SlotT, usize N>
void DetachSynthBusCmdRt(std::array<SlotT, N>& buses, SynthBusHandle handle) noexcept {
    for (SlotT& slot : buses) {
        if (!slot.active || slot.handle != handle) continue;
        slot = SlotT{};
        return;
    }
}

template <typename SlotT, usize N>
void SetSynthBusGainCmdRt(std::array<SlotT, N>& buses, SynthBusHandle handle, f32 gain) noexcept {
    for (SlotT& slot : buses) {
        if (!slot.active || slot.handle != handle) continue;
        slot.gain = gain;
        return;
    }
}

template <typename VoiceT> void StopVoiceCmdRt(MutSpan<VoiceT> voices, VoiceHandle handle) noexcept {
    for (VoiceT& v : voices) {
        if (!v.active || v.handle != handle) continue;
        v = VoiceT{};
        return;
    }
}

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
            v.pan = internal::ComputeSpatialPan(v.pos, listener_pos, listener_right);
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
    : m_sample_rate(sample_rate), m_channels(channels) {
    m_voices.resize(std::max<usize>(initial_voice_capacity, kMinVoiceCapacity));
    const usize scratch_samples = static_cast<usize>(max_block_frames) * std::max<u32>(channels, 1u);
    m_synth_scratch.resize(scratch_samples, 0.0f);
    m_music_scratch.resize(scratch_samples, 0.0f);
    m_master_ramp.Configure(sample_rate);
    m_master_ramp.Reset(1.0f);
    ResetMasteringStateRt();
}

SoundWorld::~SoundWorld() {
    CloseOutputStream();
}

VoiceHandle SoundWorld::AllocateVoiceHandle() noexcept {
    u32 id = m_next_voice_id.fetch_add(1u, std::memory_order_relaxed);
    if (id == 0u) id = m_next_voice_id.fetch_add(1u, std::memory_order_relaxed);
    return VoiceHandle{id};
}

SynthBusHandle SoundWorld::AllocateSynthBusHandle() noexcept {
    u32 id = m_next_bus_id.fetch_add(1u, std::memory_order_relaxed);
    if (id == 0u) id = m_next_bus_id.fetch_add(1u, std::memory_order_relaxed);
    return SynthBusHandle{id};
}

bool SoundWorld::PlayClip(const AudioClip* clip, Vec3 world_pos, f32 gain, bool looping,
                          VoiceHandle* out_handle) noexcept {
    if (sim::IsResimulating()) return false;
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

bool SoundWorld::StopVoice(VoiceHandle h) noexcept {
    if (!h.Valid()) return false;
    AudioCommand cmd{};
    cmd.kind = CmdKind::StopVoice;
    cmd.handle = h;
    return m_cmd_ring.Push(cmd);
}

bool SoundWorld::StopAll(bool detach_synths) noexcept {
    AudioCommand cmd{};
    cmd.kind = CmdKind::StopAll;
    cmd.detach_synths = detach_synths;
    if (m_cmd_ring.Push(cmd)) return true;
    if (detach_synths) m_pending_stop_detach_synths.store(true, std::memory_order_release);
    m_pending_stop_all.store(true, std::memory_order_release);
    return true;
}

void SoundWorld::SetReverbEnabled(bool enabled) noexcept {
    m_reverb_enabled.store(enabled, std::memory_order_release);
}

bool SoundWorld::SetListener(Vec3 position, Vec3 right_axis) noexcept {
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetListener;
    cmd.pos = position;
    cmd.right = right_axis;
    return m_cmd_ring.Push(cmd);
}

bool SoundWorld::AttachSynthNode(const AudioSynthNode& node, SynthBusHandle* out_handle) noexcept {
    const SynthBusHandle handle = AttachSynthBus(node, 1.0f);
    if (!handle.Valid()) return false;
    if (out_handle != nullptr) *out_handle = handle;
    return true;
}

SynthBusHandle SoundWorld::AttachSynthBus(const AudioSynthNode& node, f32 gain, SynthRole role) noexcept {
    if (node.abi_version != ENGINE_AUDIO_SYNTH_ABI_VERSION || node.struct_size < sizeof(AudioSynthNode) ||
        node.render_fn == nullptr || !std::isfinite(gain)) {
        return SynthBusHandle{};
    }
    const SynthBusHandle handle = AllocateSynthBusHandle();
    AudioCommand cmd{};
    cmd.kind = CmdKind::AttachSynth;
    cmd.bus_handle = handle;
    cmd.gain = std::clamp(gain, 0.0f, kMaxBusGain);
    cmd.synth = node;
    cmd.role = role;
    if (!m_cmd_ring.Push(cmd)) return SynthBusHandle{};
    return handle;
}

bool SoundWorld::DetachSynthBus(SynthBusHandle handle) noexcept {
    if (!handle.Valid()) return false;
    AudioCommand cmd{};
    cmd.kind = CmdKind::DetachSynthBus;
    cmd.bus_handle = handle;
    return m_cmd_ring.Push(cmd);
}

bool SoundWorld::SetSynthBusGain(SynthBusHandle handle, f32 gain) noexcept {
    if (!handle.Valid() || !std::isfinite(gain)) return false;
    AudioCommand cmd{};
    cmd.kind = CmdKind::SetSynthBusGain;
    cmd.bus_handle = handle;
    cmd.gain = std::clamp(gain, 0.0f, kMaxBusGain);
    return m_cmd_ring.Push(cmd);
}

bool SoundWorld::DetachSynthNode() noexcept {
    AudioCommand cmd{};
    cmd.kind = CmdKind::DetachSynth;
    return m_cmd_ring.Push(cmd);
}

void SoundWorld::SetBusMix(f32 master_gain, f32 sfx_gain, bool mono) noexcept {
    m_master_gain.store(std::clamp(master_gain, 0.0f, kMaxBusGain), std::memory_order_relaxed);
    m_sfx_gain.store(std::clamp(sfx_gain, 0.0f, kMaxBusGain), std::memory_order_relaxed);
    m_mono.store(mono, std::memory_order_relaxed);
}

void SoundWorld::SetPaused(bool paused) noexcept {
    m_paused.store(paused, std::memory_order_release);
}

void SoundWorld::SetMuted(bool muted) noexcept {
    m_muted.store(muted, std::memory_order_release);
}

void SoundWorld::SetStudioMastering(bool enabled) noexcept {
    m_studio_mastering.store(enabled, std::memory_order_release);
}

void SoundWorld::SetAudioDucking(bool enabled) noexcept {
    m_audio_ducking.store(enabled, std::memory_order_release);
}

void SoundWorld::SetTraceEnabled(bool enabled) noexcept {
    m_trace_enabled.store(enabled, std::memory_order_release);
}

usize SoundWorld::DrainTraceEvents(MutSpan<AudioTraceEvent> out) noexcept {
    usize count = 0u;
    AudioTraceEvent ev{};
    while (count < out.size() && m_trace_ring.Pop(ev)) {
        out[count++] = ev;
    }
    return count;
}

void SoundWorld::ResetReverbStateRt() noexcept {
    m_reverb.delay_l.fill(0.0f);
    m_reverb.delay_r.fill(0.0f);
    m_reverb.lp_l = 0.0f;
    m_reverb.lp_r = 0.0f;
    m_reverb.cursor = 0u;
    m_reverb.wet = 0.0f;
    m_reverb.active = false;
}

void SoundWorld::ResetMasteringStateRt() noexcept {
    constexpr f32 kMasterDcBlockHz = 12.0f;
    const f32 sr = static_cast<f32>(std::max<u32>(m_sample_rate, 1u));
    m_mastering.dc_blocker_l.Configure(kMasterDcBlockHz, sr);
    m_mastering.dc_blocker_r.Configure(kMasterDcBlockHz, sr);
    m_mastering.dc_blocker_l.Reset();
    m_mastering.dc_blocker_r.Reset();
    m_mastering.limiter.Configure(sr);
    m_mastering.limiter.Reset();
    m_mastering.active = false;
}

void SoundWorld::StopAllRt(bool detach_synths) noexcept {
    for (Voice& v : m_voices) v = Voice{};
    for (usize i = 0u; i < kVoiceMeterSlots; ++i) {
        m_voice_levels[i].store(0.0f, std::memory_order_relaxed);
    }
    m_active_voice_count.store(0u, std::memory_order_relaxed);
    ResetReverbStateRt();
    ResetMasteringStateRt();
    if (detach_synths) {
        for (SynthBusSlot& slot : m_synth_buses) slot = SynthBusSlot{};
        m_active_synth_bus_count.store(0u, std::memory_order_release);
    }
}

void SoundWorld::RecordTraceEventRt(u64 start_us, u32 duration_us, u32 frames, u32 active_voices,
                                    u32 active_synth_buses) noexcept {
    const AudioTraceEvent ev{
        .start_us = start_us,
        .duration_us = duration_us,
        .frames = frames,
        .active_voices = active_voices,
        .active_synth_buses = active_synth_buses,
    };
    if (!m_trace_ring.Push(ev)) {
        m_lost_trace_events.fetch_add(1u, std::memory_order_relaxed);
    }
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
            AttachSynthCmdRt(m_synth_buses, cmd);
            m_active_synth_bus_count.store(CountActiveSynthBusesRt(m_synth_buses), std::memory_order_release);
            break;
        case CmdKind::DetachSynth:
            for (SynthBusSlot& slot : m_synth_buses) slot = SynthBusSlot{};
            m_active_synth_bus_count.store(0u, std::memory_order_release);
            break;
        case CmdKind::DetachSynthBus:
            DetachSynthBusCmdRt(m_synth_buses, cmd.bus_handle);
            m_active_synth_bus_count.store(CountActiveSynthBusesRt(m_synth_buses), std::memory_order_release);
            break;
        case CmdKind::SetSynthBusGain:
            SetSynthBusGainCmdRt(m_synth_buses, cmd.bus_handle, cmd.gain);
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
        case CmdKind::StopVoice:
            StopVoiceCmdRt(MutSpan<Voice>{m_voices}, cmd.handle);
            break;
        case CmdKind::StopAll:
            StopAllRt(cmd.detach_synths);
            break;
        }
    }
    if (m_pending_stop_all.exchange(false, std::memory_order_acq_rel)) {
        StopAllRt(m_pending_stop_detach_synths.exchange(false, std::memory_order_acq_rel));
    }
}

} // namespace client
