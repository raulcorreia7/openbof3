#pragma once

// Audio facade wrapping flat C11 openbof::AudioServiceTable with BGM crossfade, spatial SFX, XA voices,
// Hardware vs StudioHd reverb presets, AudioCueRing draining, and a lock-free stereo PCM synth.
// Strictly engine::client-free.

#include <bof3/audio_cues.hpp>
#include <bof3/types.hpp>
#include <engine/base/math.hpp>
#include <openbof/contract.hpp>

#include <array>
#include <atomic>

namespace bof3::audio {

using namespace core;

enum class AudioProfile : u8 {
    Hardware = 0, // PS1 0-LSB faithful reverb preset
    StudioHd = 1, // Studio HD reverb preset
};

enum class SynthWave : u8 {
    Sine = 0,
    Square,
    Triangle,
};

struct VolumeMix {
    f32 master = 1.0f;
    f32 music = 0.85f;
    f32 sfx = 0.90f;
    f32 voice = 1.0f;
    bool mono = false;
    bool muted = false;
};

struct SynthVoice {
    std::atomic<bool> active{false};
    std::atomic<u8> wave{static_cast<u8>(SynthWave::Sine)};
    std::atomic<f32> freq_hz{440.0f};
    std::atomic<f32> gain{0.0f};
    std::atomic<u32> frames_remaining{0u};
    std::atomic<u32> total_frames{1u};
    f32 phase = 0.0f;
};

// Allocation-free, lock-free stereo PCM synthesizer for UI chimes and test tones.
class ToneSynth {
public:
    static constexpr usize kMaxVoices = 8u;
    static constexpr usize kDefaultBlockFrames = 256u;
    static constexpr u32 kDefaultSampleRate = 48000u;

    ToneSynth() noexcept = default;

    bool Trigger(f32 freq_hz, f32 duration_sec, f32 gain = 0.25f, SynthWave wave = SynthWave::Sine,
                 u32 sample_rate = kDefaultSampleRate) noexcept;
    void StopAll() noexcept;
    [[nodiscard]] usize ActiveVoiceCount() const noexcept;

    // Zero heap allocations, zero locks, bounded loop safe for real-time audio submission.
    void MixStereo(i16* stereo_out, usize frame_count, u32 sample_rate = kDefaultSampleRate) noexcept;

private:
    std::array<SynthVoice, kMaxVoices> m_voices{};
    std::atomic<u32> m_next_slot{0u};
};

class SoundEngine {
public:
    static constexpr u32 kHardwareReverbPreset = 0u;
    static constexpr u32 kStudioHdReverbPreset = 1u;
    static constexpr f32 kSpatialMaxDistance = 24.0f;

    SoundEngine() noexcept = default;

    void AttachServices(const openbof::HostServiceTable* services) noexcept { m_services = services; }
    bool LoadBank(u64 bank_id, ByteSpan data, const openbof::HostServiceTable* services = nullptr);

    bool ApplyProfile(AudioProfile profile, u32 preset_override = 0u, bool use_override = false,
                      const openbof::HostServiceTable* services = nullptr);
    bool ApplyVolume(const VolumeMix& mix, const openbof::HostServiceTable* services = nullptr);
    bool SetMuted(bool muted, const openbof::HostServiceTable* services = nullptr);
    bool SetMono(bool mono, const openbof::HostServiceTable* services = nullptr);

    bool PlayBgm(u64 track_id, f32 gain = 1.0f, bool loop = true, u32 fade_ms = 500u,
                 const openbof::HostServiceTable* services = nullptr);
    bool StopBgm(u32 fade_ms = 500u, const openbof::HostServiceTable* services = nullptr);
    bool PlaySfx(u64 sound_id, f32 gain = 1.0f, f32 pitch = 1.0f, Vec3 world_pos = {}, bool spatial = false,
                 Vec3 listener_pos = {}, const openbof::HostServiceTable* services = nullptr);
    bool PlayVoice(u64 stream_id, f32 gain = 1.0f, const openbof::HostServiceTable* services = nullptr);

    void QueueChime(f32 freq_hz, f32 duration_sec, f32 gain = 0.25f, SynthWave wave = SynthWave::Sine) noexcept;
    bool SubmitSynth(usize frame_count = ToneSynth::kDefaultBlockFrames,
                     u32 sample_rate = ToneSynth::kDefaultSampleRate,
                     const openbof::HostServiceTable* services = nullptr);
    usize ConsumeCueRing(AudioCueRing& cues, const openbof::HostServiceTable* services = nullptr);
    void Tick(f64 dt, const openbof::HostServiceTable* services = nullptr);

    [[nodiscard]] AudioProfile Profile() const noexcept { return m_profile; }
    [[nodiscard]] u32 ReverbPreset() const noexcept { return m_reverb_preset; }
    [[nodiscard]] const VolumeMix& Mix() const noexcept { return m_mix; }
    [[nodiscard]] u64 ActiveTrack() const noexcept { return m_active_track; }
    [[nodiscard]] u64 PendingTrack() const noexcept { return m_pending_track; }
    [[nodiscard]] bool Crossfading() const noexcept { return m_crossfading; }
    [[nodiscard]] f32 BgmGain() const noexcept { return m_bgm_gain; }
    [[nodiscard]] ToneSynth& Synth() noexcept { return m_synth; }
    [[nodiscard]] const ToneSynth& Synth() const noexcept { return m_synth; }

private:
    [[nodiscard]] const openbof::HostServiceTable*
    ResolveServices(const openbof::HostServiceTable* override_services) const noexcept;
    [[nodiscard]] static u64 CueToSoundId(AudioCueKind kind) noexcept;

    const openbof::HostServiceTable* m_services = nullptr;
    AudioProfile m_profile = AudioProfile::Hardware;
    u32 m_reverb_preset = kHardwareReverbPreset;
    VolumeMix m_mix{};
    u64 m_active_track = 0u;
    f32 m_bgm_gain = 1.0f;
    u64 m_pending_track = 0u;
    bool m_pending_loop = true;
    f32 m_pending_gain = 1.0f;
    f32 m_fade_remaining_sec = 0.0f;
    bool m_crossfading = false;
    ToneSynth m_synth{};
    std::array<i16, ToneSynth::kDefaultBlockFrames * 2u> m_mix_buffer{};
};

} // namespace bof3::audio
