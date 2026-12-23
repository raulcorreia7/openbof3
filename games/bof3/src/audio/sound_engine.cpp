#include "audio/sound_engine.hpp"

#include <algorithm>
#include <cmath>

namespace bof3::audio {

namespace {

constexpr f32 kTwoPi = 2.0f * math::kPi;
constexpr f32 kPcmPeak = 32767.0f;
constexpr u64 kCueSoundBaseId = 0x5E00'0000ULL;

[[nodiscard]] f32 SampleWave(SynthWave wave, f32 phase) noexcept {
    switch (wave) {
    case SynthWave::Sine:
        return std::sin(phase * kTwoPi);
    case SynthWave::Square:
        return phase < 0.5f ? 1.0f : -1.0f;
    case SynthWave::Triangle:
        return phase < 0.5f ? (phase * 4.0f - 1.0f) : (3.0f - phase * 4.0f);
    }
    return 0.0f;
}

[[nodiscard]] f32 Clamp01(f32 value) noexcept {
    return std::clamp(value, 0.0f, 1.0f);
}

[[nodiscard]] f32 ComputeSpatialPan(Vec3 world_pos, Vec3 listener_pos) noexcept {
    const f32 dx = world_pos.x - listener_pos.x;
    return std::clamp(dx / SoundEngine::kSpatialMaxDistance, -1.0f, 1.0f);
}

[[nodiscard]] f32 ComputeSpatialAttenuation(Vec3 world_pos, Vec3 listener_pos) noexcept {
    const f32 dx = world_pos.x - listener_pos.x;
    const f32 dy = world_pos.y - listener_pos.y;
    const f32 dz = world_pos.z - listener_pos.z;
    const f32 dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    return Clamp01(1.0f - dist / SoundEngine::kSpatialMaxDistance);
}

} // namespace

bool ToneSynth::Trigger(f32 freq_hz, f32 duration_sec, f32 gain, SynthWave wave, u32 sample_rate) noexcept {
    if (freq_hz <= 0.0f || duration_sec <= 0.0f || sample_rate == 0u) return false;
    const u32 frames = static_cast<u32>(std::max(1.0f, std::round(duration_sec * static_cast<f32>(sample_rate))));
    const usize start = static_cast<usize>(m_next_slot.fetch_add(1u, std::memory_order_relaxed)) % kMaxVoices;
    for (usize offset = 0u; offset < kMaxVoices; ++offset) {
        SynthVoice& v = m_voices[(start + offset) % kMaxVoices];
        if (!v.active.load(std::memory_order_acquire) || offset + 1u == kMaxVoices) {
            v.wave.store(static_cast<u8>(wave), std::memory_order_relaxed);
            v.freq_hz.store(freq_hz, std::memory_order_relaxed);
            v.gain.store(Clamp01(gain), std::memory_order_relaxed);
            v.total_frames.store(frames, std::memory_order_relaxed);
            v.frames_remaining.store(frames, std::memory_order_relaxed);
            v.phase = 0.0f;
            v.active.store(true, std::memory_order_release);
            return true;
        }
    }
    return false;
}

void ToneSynth::StopAll() noexcept {
    for (auto& v : m_voices) {
        v.active.store(false, std::memory_order_release);
        v.frames_remaining.store(0u, std::memory_order_relaxed);
    }
}

usize ToneSynth::ActiveVoiceCount() const noexcept {
    usize count = 0u;
    for (const auto& v : m_voices) {
        if (v.active.load(std::memory_order_acquire)) ++count;
    }
    return count;
}

void ToneSynth::MixStereo(i16* stereo_out, usize frame_count, u32 sample_rate) noexcept {
    if (stereo_out == nullptr || frame_count == 0u || sample_rate == 0u) return;
    const f32 inv_rate = 1.0f / static_cast<f32>(sample_rate);
    for (usize frame = 0u; frame < frame_count; ++frame) {
        f32 accum = 0.0f;
        for (auto& v : m_voices) {
            if (!v.active.load(std::memory_order_acquire)) continue;
            const u32 rem = v.frames_remaining.load(std::memory_order_relaxed);
            if (rem == 0u) {
                v.active.store(false, std::memory_order_release);
                continue;
            }
            const u32 total = std::max<u32>(1u, v.total_frames.load(std::memory_order_relaxed));
            const f32 env = static_cast<f32>(rem) / static_cast<f32>(total);
            const auto wave = static_cast<SynthWave>(v.wave.load(std::memory_order_relaxed));
            accum += SampleWave(wave, v.phase) * v.gain.load(std::memory_order_relaxed) * env;
            v.phase += v.freq_hz.load(std::memory_order_relaxed) * inv_rate;
            if (v.phase >= 1.0f) v.phase -= std::floor(v.phase);
            v.frames_remaining.store(rem - 1u, std::memory_order_relaxed);
            if (rem == 1u) v.active.store(false, std::memory_order_release);
        }
        const i16 sample = static_cast<i16>(std::lround(std::clamp(accum, -1.0f, 1.0f) * kPcmPeak));
        stereo_out[frame * 2u] = sample;
        stereo_out[frame * 2u + 1u] = sample;
    }
}

const openbof::HostServiceTable*
SoundEngine::ResolveServices(const openbof::HostServiceTable* override_services) const noexcept {
    return override_services != nullptr ? override_services : m_services;
}

u64 SoundEngine::CueToSoundId(AudioCueKind kind) noexcept {
    return kCueSoundBaseId + static_cast<u64>(kind);
}

bool SoundEngine::LoadBank(u64 bank_id, ByteSpan data, const openbof::HostServiceTable* services) {
    const openbof::HostServiceTable* svc = ResolveServices(services);
    if (!openbof::SupportsAudio(svc) || svc->audio->load_bank == nullptr || data.empty()) return false;
    return svc->audio->load_bank(svc->host, bank_id, reinterpret_cast<const u8*>(data.data()), data.size());
}

bool SoundEngine::ApplyProfile(AudioProfile profile, u32 preset_override, bool use_override,
                               const openbof::HostServiceTable* services) {
    m_profile = profile;
    m_reverb_preset = use_override
                          ? preset_override
                          : (profile == AudioProfile::Hardware ? kHardwareReverbPreset : kStudioHdReverbPreset);
    const openbof::HostServiceTable* svc = ResolveServices(services);
    if (!openbof::SupportsAudio(svc) || svc->audio->set_reverb == nullptr) return false;
    const u8 mode = profile == AudioProfile::Hardware ? static_cast<u8>(openbof::kReverbHardware)
                                                      : static_cast<u8>(openbof::kReverbStudio);
    return svc->audio->set_reverb(svc->host, mode, m_reverb_preset);
}

bool SoundEngine::ApplyVolume(const VolumeMix& mix, const openbof::HostServiceTable* services) {
    m_mix.master = Clamp01(mix.master);
    m_mix.music = Clamp01(mix.music);
    m_mix.sfx = Clamp01(mix.sfx);
    m_mix.voice = Clamp01(mix.voice);
    m_mix.mono = mix.mono;
    m_mix.muted = mix.muted;
    const openbof::HostServiceTable* svc = ResolveServices(services);
    if (!openbof::SupportsAudio(svc) || svc->audio->set_volume == nullptr) return false;
    const f32 effective_master = m_mix.muted ? 0.0f : m_mix.master;
    return svc->audio->set_volume(svc->host, effective_master, m_mix.music, m_mix.sfx, m_mix.mono);
}

bool SoundEngine::SetMuted(bool muted, const openbof::HostServiceTable* services) {
    VolumeMix next = m_mix;
    next.muted = muted;
    return ApplyVolume(next, services);
}

bool SoundEngine::SetMono(bool mono, const openbof::HostServiceTable* services) {
    VolumeMix next = m_mix;
    next.mono = mono;
    return ApplyVolume(next, services);
}

bool SoundEngine::PlayBgm(u64 track_id, f32 gain, bool loop, u32 fade_ms, const openbof::HostServiceTable* services) {
    const openbof::HostServiceTable* svc = ResolveServices(services);
    const f32 clamped_gain = Clamp01(gain);
    if (m_active_track != 0u && m_active_track != track_id && fade_ms > 0u) {
        m_pending_track = track_id;
        m_pending_gain = clamped_gain;
        m_pending_loop = loop;
        m_fade_remaining_sec = static_cast<f32>(fade_ms) * 0.001f;
        m_crossfading = true;
        if (openbof::SupportsAudio(svc) && svc->audio->stop_music != nullptr) {
            return svc->audio->stop_music(svc->host, fade_ms);
        }
        return true;
    }
    m_active_track = track_id;
    m_bgm_gain = clamped_gain;
    m_crossfading = false;
    m_pending_track = 0u;
    if (!openbof::SupportsAudio(svc) || svc->audio->play_music == nullptr) return false;
    const f32 mix_gain = m_mix.muted ? 0.0f : (clamped_gain * m_mix.music * m_mix.master);
    return svc->audio->play_music(svc->host, track_id, mix_gain, loop);
}

bool SoundEngine::StopBgm(u32 fade_ms, const openbof::HostServiceTable* services) {
    m_active_track = 0u;
    m_pending_track = 0u;
    m_crossfading = false;
    m_fade_remaining_sec = 0.0f;
    const openbof::HostServiceTable* svc = ResolveServices(services);
    if (!openbof::SupportsAudio(svc) || svc->audio->stop_music == nullptr) return false;
    return svc->audio->stop_music(svc->host, fade_ms);
}

bool SoundEngine::PlaySfx(u64 sound_id, f32 gain, f32 pitch, Vec3 world_pos, bool spatial, Vec3 listener_pos,
                          const openbof::HostServiceTable* services) {
    const openbof::HostServiceTable* svc = ResolveServices(services);
    if (!openbof::SupportsAudio(svc) || svc->audio->play_sound == nullptr) return false;
    const f32 atten = spatial ? ComputeSpatialAttenuation(world_pos, listener_pos) : 1.0f;
    const f32 pan = (spatial && !m_mix.mono) ? ComputeSpatialPan(world_pos, listener_pos) : 0.0f;
    const f32 mix_gain = m_mix.muted ? 0.0f : (Clamp01(gain) * atten * m_mix.sfx * m_mix.master);
    const openbof::SoundCue sound{
        sound_id, mix_gain, std::clamp(pitch, 0.25f, 4.0f), pan, {world_pos.x, world_pos.y, world_pos.z}, spatial,
    };
    return svc->audio->play_sound(svc->host, &sound);
}

bool SoundEngine::PlayVoice(u64 stream_id, f32 gain, const openbof::HostServiceTable* services) {
    const openbof::HostServiceTable* svc = ResolveServices(services);
    if (!openbof::SupportsAudio(svc) || svc->audio->play_voice == nullptr) return false;
    const f32 mix_gain = m_mix.muted ? 0.0f : (Clamp01(gain) * m_mix.voice * m_mix.master);
    return svc->audio->play_voice(svc->host, stream_id, mix_gain);
}

void SoundEngine::QueueChime(f32 freq_hz, f32 duration_sec, f32 gain, SynthWave wave) noexcept {
    (void)m_synth.Trigger(freq_hz, duration_sec, gain, wave);
}

bool SoundEngine::SubmitSynth(usize frame_count, u32 sample_rate, const openbof::HostServiceTable* services) {
    const openbof::HostServiceTable* svc = ResolveServices(services);
    if (!openbof::SupportsAudio(svc) || svc->audio->submit_pcm == nullptr) return false;
    const usize clamped = std::min<usize>(frame_count, ToneSynth::kDefaultBlockFrames);
    if (clamped == 0u) return false;
    m_synth.MixStereo(m_mix_buffer.data(), clamped, sample_rate);
    return svc->audio->submit_pcm(svc->host, m_mix_buffer.data(), clamped, sample_rate);
}

usize SoundEngine::ConsumeCueRing(AudioCueRing& cues, const openbof::HostServiceTable* services) {
    usize dispatched = 0u;
    AudioCueEvent ev{};
    while (cues.Pop(ev)) {
        if (ev.kind == AudioCueKind::None) continue;
        (void)PlaySfx(CueToSoundId(ev.kind), 1.0f, 1.0f, {}, false, {}, services);
        ++dispatched;
    }
    return dispatched;
}

void SoundEngine::Tick(f64 dt, const openbof::HostServiceTable* services) {
    if (!m_crossfading) return;
    m_fade_remaining_sec -= static_cast<f32>(std::max(dt, 0.0));
    if (m_fade_remaining_sec > 0.0f) return;
    const u64 next_track = m_pending_track;
    const f32 next_gain = m_pending_gain;
    const bool next_loop = m_pending_loop;
    m_crossfading = false;
    m_pending_track = 0u;
    m_active_track = 0u;
    if (next_track != 0u) {
        (void)PlayBgm(next_track, next_gain, next_loop, 0u, services);
    }
}

} // namespace bof3::audio
