#pragma once

// Lock-free 3D audio mixer, SPSC command ring buffer (zero RT-thread allocations/mutexes),
// C-ABI AudioSynthNode custom DSP hook, WAV/FLAC/OGG decoding via miniaudio,
// portable auto-vectorized stereo mixing, and optional SDL_AudioStream output seam.

#include <engine/core/audio_clip.hpp>
#include <engine/core/audio_dsp.hpp>
#include <engine/core/audio_ramp.hpp>
#include <engine/core/audio_synth.h>
#include <engine/core/math/vector.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/memory/spsc_ring.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace platform {
class AudioOutputDevice;
}

namespace client {

using core::AudioClip;
using core::ByteSpan;
using core::Expected;
using core::f32;
using core::f64;
using core::Opt;
using core::SPSCRingBuffer;
using core::Str;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec3;

inline constexpr u32 kDefaultAudioSampleRateHz = 48000u;
inline constexpr u32 kDefaultAudioChannels = 2u;
inline constexpr usize kDefaultInitialVoiceCapacity = 256u;
inline constexpr u32 kDefaultAudioBlockFrames = 2048u;
inline constexpr usize kAudioCommandRingCapacity = 1024u;
inline constexpr usize kAudioTraceRingCapacity = 1024u;
inline constexpr usize kMaxSynthBuses = 8u;
inline constexpr usize kVoiceMeterSlots = kDefaultInitialVoiceCapacity;

struct AudioMeterSnapshot {
    std::array<f32, kVoiceMeterSlots> voice_levels{};
    u32 active_voices = 0u;
    bool reverb_enabled = false;
};

struct AudioTraceEvent {
    u64 start_us = 0u;
    u32 duration_us = 0u;
    u32 frames = 0u;
    u32 active_voices = 0u;
    u32 active_synth_buses = 0u;
};

struct VoiceHandle {
    u32 id = 0;

    [[nodiscard]] constexpr bool Valid() const noexcept { return id != 0u; }
    [[nodiscard]] explicit constexpr operator bool() const noexcept { return Valid(); }
    [[nodiscard]] constexpr bool operator==(const VoiceHandle&) const noexcept = default;
};

enum class SynthRole : u8 { Effects, Music };

struct SynthBusHandle {
    u32 id = 0u;

    [[nodiscard]] constexpr bool Valid() const noexcept { return id != 0u; }
    [[nodiscard]] explicit constexpr operator bool() const noexcept { return Valid(); }
    [[nodiscard]] constexpr bool operator==(const SynthBusHandle&) const noexcept = default;
};

// Decodes WAV / FLAC / OGG / MP3 from memory into interleaved float32 PCM via miniaudio.
[[nodiscard]] Expected<AudioClip, Str> DecodeAudioMemory(ByteSpan encoded_bytes,
                                                         u32 target_sample_rate = kDefaultAudioSampleRateHz,
                                                         u32 target_channels = kDefaultAudioChannels);

// Add interleaved stereo frames with independent gains. Source and destination must not overlap.
void MixAddStereoSimd(f32* dst, const f32* src, usize frame_count, f32 gain_l, f32 gain_r) noexcept;

// Add mono frames into interleaved stereo output with independent L/R gains.
void MixAddMonoToStereoSimd(f32* dst_interleaved, const f32* src_mono, usize frame_count, f32 gain_l,
                            f32 gain_r) noexcept;

// Scale a contiguous float32 buffer in-place by gain.
void ScaleBufferSimd(f32* buf, usize sample_count, f32 gain) noexcept;

// Downmix interleaved stereo frames to dual-mono scaled by master_gain.
void DownmixStereoToMonoSimd(f32* interleaved, usize frame_count, f32 master_gain) noexcept;

// Count interleaved stereo frames where |L| > eps or |R| > eps.
[[nodiscard]] u32 CountAudibleFramesStereoSimd(const f32* interleaved, usize frame_count, f32 eps) noexcept;

// Name of the mixer implementation used in benchmark reports.
[[nodiscard]] const char* AudioSimdTargetName() noexcept;

class SoundWorld {
public:
    explicit SoundWorld(u32 sample_rate = kDefaultAudioSampleRateHz, u32 channels = kDefaultAudioChannels,
                        usize initial_voice_capacity = kDefaultInitialVoiceCapacity,
                        u32 max_block_frames = kDefaultAudioBlockFrames);
    ~SoundWorld();

    SoundWorld(const SoundWorld&) = delete;
    SoundWorld& operator=(const SoundWorld&) = delete;

    // Game-thread API (pushes lock-free commands over SPSC ring; never blocks RT audio thread).
    [[nodiscard]] bool PlayClip(const AudioClip* clip, Vec3 world_pos, f32 gain = 1.0f, bool looping = false,
                                VoiceHandle* out_handle = nullptr) noexcept;
    [[nodiscard]] VoiceHandle PlayVoice(const AudioClip* clip, Vec3 world_pos, f32 gain = 1.0f,
                                        bool looping = false) noexcept;
    // Smoothly ramps a playing voice's linear gain or stereo pan (-1..+1) inside the RT audio mix callback.
    [[nodiscard]] bool SetVoiceAutoVol(VoiceHandle h, f32 target_gain, f32 duration_sec) noexcept;
    [[nodiscard]] bool SetVoiceAutoPan(VoiceHandle h, f32 target_pan, f32 duration_sec) noexcept;
    // Sets a playing voice's pitch playback ratio (clamped to [0.0625, 8.0]) or immediate stereo pan (-1..+1).
    [[nodiscard]] bool SetVoicePitchRatio(VoiceHandle h, f32 pitch_ratio) noexcept;
    [[nodiscard]] bool SetVoicePan(VoiceHandle h, f32 pan) noexcept;
    // Stops a single voice or all active voices (with deterministic reverb/state cleanup).
    [[nodiscard]] bool StopVoice(VoiceHandle h) noexcept;
    [[nodiscard]] bool StopAll(bool detach_synths = false) noexcept;
    // Toggles the pre-allocated stereo feedback comb reverb send with a click-free wet ramp.
    void SetReverbEnabled(bool enabled) noexcept;
    [[nodiscard]] bool ReverbEnabled() const noexcept { return m_reverb_enabled.load(std::memory_order_acquire); }
    [[nodiscard]] bool SetListener(Vec3 position, Vec3 right_axis) noexcept;
    // Multi-bus synth/stream API: concurrent buses mix additively without overwriting distinct node IDs.
    [[nodiscard]] bool AttachSynthNode(const AudioSynthNode& node, SynthBusHandle* out_handle = nullptr) noexcept;
    [[nodiscard]] SynthBusHandle AttachSynthBus(const AudioSynthNode& node, f32 gain = 1.0f,
                                                SynthRole role = SynthRole::Effects) noexcept;
    [[nodiscard]] bool DetachSynthBus(SynthBusHandle handle) noexcept;
    [[nodiscard]] bool SetSynthBusGain(SynthBusHandle handle, f32 gain) noexcept;
    [[nodiscard]] bool DetachSynthNode() noexcept;
    [[nodiscard]] u32 ActiveSynthBusCount() const noexcept {
        return m_active_synth_bus_count.load(std::memory_order_acquire);
    }
    // Lock-free atomic master/SFX bus gains, pause/mute cosine transitions, and mono downmix toggle.
    void SetBusMix(f32 master_gain, f32 sfx_gain, bool mono) noexcept;
    void SetPaused(bool paused) noexcept;
    [[nodiscard]] bool IsPaused() const noexcept { return m_paused.load(std::memory_order_acquire); }
    void SetMuted(bool muted) noexcept;
    [[nodiscard]] bool IsMuted() const noexcept { return m_muted.load(std::memory_order_acquire); }
    // Lock-free atomic mastering (12 Hz DC block + true-peak lookahead limiter) and dynamic ducking controls.
    void SetStudioMastering(bool enabled) noexcept;
    [[nodiscard]] bool StudioMastering() const noexcept { return m_studio_mastering.load(std::memory_order_acquire); }
    void SetAudioDucking(bool enabled) noexcept;
    [[nodiscard]] bool AudioDucking() const noexcept { return m_audio_ducking.load(std::memory_order_acquire); }
    // Lock-free RT audio telemetry ring buffer (bounded SPSC, non-RT drain).
    void SetTraceEnabled(bool enabled) noexcept;
    [[nodiscard]] bool TraceEnabled() const noexcept { return m_trace_enabled.load(std::memory_order_acquire); }
    [[nodiscard]] usize DrainTraceEvents(MutSpan<AudioTraceEvent> out) noexcept;
    [[nodiscard]] u64 LostTraceEvents() const noexcept { return m_lost_trace_events.load(std::memory_order_acquire); }
    void ResetLostTraceEvents() noexcept { m_lost_trace_events.store(0u, std::memory_order_release); }

    // Real-time audio callback: ZERO heap allocations, ZERO mutexes, ZERO syscalls.
    void RenderAudioFrames(f32* out_interleaved, u32 frames, u32 channels) noexcept;

    // Optional audio output stream seam delegated to platform::AudioOutputDevice.
    [[nodiscard]] bool OpenOutputStream();
    void CloseOutputStream() noexcept;
    [[nodiscard]] bool IsOutputStreamOpen() const noexcept;

    [[nodiscard]] u32 SampleRate() const noexcept { return m_sample_rate; }
    [[nodiscard]] u32 Channels() const noexcept { return m_channels; }
    [[nodiscard]] u64 XrunCount() const noexcept { return m_xrun_count.load(std::memory_order_acquire); }
    [[nodiscard]] u64 AudibleFrames() const noexcept { return m_audible_frames.load(std::memory_order_acquire); }
    [[nodiscard]] u64 RenderedFrames() const noexcept { return m_rendered_frames.load(std::memory_order_acquire); }
    [[nodiscard]] AudioMeterSnapshot MeterSnapshot() const noexcept {
        AudioMeterSnapshot snap{};
        for (usize i = 0u; i < kVoiceMeterSlots; ++i) {
            snap.voice_levels[i] = m_voice_levels[i].load(std::memory_order_relaxed);
        }
        snap.active_voices = m_active_voice_count.load(std::memory_order_relaxed);
        snap.reverb_enabled = m_reverb_enabled.load(std::memory_order_relaxed);
        return snap;
    }

private:
    static constexpr usize kReverbDelayFrames = 2048u;

    enum class CmdKind : u8 {
        PlayVoice = 0,
        SetListener,
        AttachSynth,
        DetachSynth,
        DetachSynthBus,
        SetSynthBusGain,
        SetVoiceAutoVol,
        SetVoiceAutoPan,
        SetVoicePitchRatio,
        SetVoicePan,
        StopVoice,
        StopAll,
    };

    struct AudioCommand {
        CmdKind kind = CmdKind::PlayVoice;
        VoiceHandle handle{};
        SynthBusHandle bus_handle{};
        const AudioClip* clip = nullptr;
        Vec3 pos{0.0f};
        Vec3 right{1.0f, 0.0f, 0.0f};
        f32 gain = 1.0f;
        f32 target_value = 0.0f;
        f32 duration_sec = 0.0f;
        bool looping = false;
        bool detach_synths = false;
        SynthRole role{};
        AudioSynthNode synth{};
    };

    struct SynthBusSlot {
        bool active = false;
        SynthBusHandle handle{};
        SynthRole role{};
        AudioSynthNode node{};
        f32 gain = 1.0f;
    };

    struct Voice {
        bool active = false;
        bool looping = false;
        bool use_manual_pan = false;
        VoiceHandle handle{};
        const AudioClip* clip = nullptr;
        usize frame_cursor = 0;
        f64 frame_frac = 0.0;
        f32 pitch_ratio = 1.0f;
        Vec3 pos{0.0f};
        f32 gain = 1.0f;
        f32 target_gain = 1.0f;
        f32 gain_step = 0.0f;
        u32 gain_ramp_frames = 0;
        f32 pan = 0.0f;
        f32 target_pan = 0.0f;
        f32 pan_step = 0.0f;
        u32 pan_ramp_frames = 0;
    };

    struct ReverbCombState {
        std::array<f32, kReverbDelayFrames> delay_l{};
        std::array<f32, kReverbDelayFrames> delay_r{};
        usize cursor = 0;
        f32 lp_l = 0.0f;
        f32 lp_r = 0.0f;
        f32 wet = 0.0f;
        bool active = false;
    };

    struct MasteringState {
        core::dsp::FirstOrderHighPass dc_blocker_l{};
        core::dsp::FirstOrderHighPass dc_blocker_r{};
        core::dsp::StereoLookaheadLimiter limiter{};
        bool active = false;
    };

    [[nodiscard]] VoiceHandle AllocateVoiceHandle() noexcept;
    [[nodiscard]] SynthBusHandle AllocateSynthBusHandle() noexcept;
    void DrainCommandsRt() noexcept;
    void ResetReverbStateRt() noexcept;
    void ResetMasteringStateRt() noexcept;
    void StopAllRt(bool detach_synths) noexcept;
    void RecordTraceEventRt(u64 start_us, u32 duration_us, u32 frames, u32 active_voices,
                            u32 active_synth_buses) noexcept;
    void ApplyReverbRt(f32* out_interleaved, u32 frames, u32 channels) noexcept;
    void ApplyMasteringRt(f32* out_interleaved, u32 frames, u32 channels) noexcept;
    void MixScoreRt(f32* out, u32 frames, u32 channels) noexcept;
    u32 MixBusesRt(f32* out, u32 frames, u32 channels, bool has_voices) noexcept;
    void MixVoicesRt(f32* out_interleaved, u32 frames, u32 channels, f32 sfx_bus, u32& active_count,
                     bool& had_voice_output) noexcept;

    SPSCRingBuffer<AudioCommand, kAudioCommandRingCapacity> m_cmd_ring{};
    SPSCRingBuffer<AudioTraceEvent, kAudioTraceRingCapacity> m_trace_ring{};
    std::atomic<u32> m_next_voice_id{1};
    std::atomic<u32> m_next_bus_id{1u};
    std::atomic<u64> m_xrun_count{0};
    std::atomic<u64> m_rendered_frames{0};
    std::atomic<u64> m_audible_frames{0};
    std::atomic<f32> m_master_gain{1.0f};
    std::atomic<f32> m_sfx_gain{1.0f};
    std::atomic<bool> m_mono{false};
    std::atomic<bool> m_paused{false};
    std::atomic<bool> m_muted{false};
    std::atomic<bool> m_reverb_enabled{false};
    std::atomic<bool> m_studio_mastering{false};
    f32 m_music_envelope = 1.0f;
    std::atomic<bool> m_audio_ducking{false};
    std::atomic<bool> m_pending_stop_all{false};
    std::atomic<bool> m_pending_stop_detach_synths{false};
    std::atomic<bool> m_trace_enabled{false};
    std::atomic<u64> m_lost_trace_events{0u};
    std::array<std::atomic<f32>, kVoiceMeterSlots> m_voice_levels{};
    std::atomic<u32> m_active_voice_count{0u};
    std::atomic<u32> m_active_synth_bus_count{0u};
    std::unique_ptr<platform::AudioOutputDevice> m_output_device;
    std::vector<Voice> m_voices;
    std::vector<f32> m_synth_scratch;
    std::vector<f32> m_music_scratch;
    ReverbCombState m_reverb{};
    MasteringState m_mastering{};
    core::audio::CosineRampEnvelope m_master_ramp{};
    std::array<SynthBusSlot, kMaxSynthBuses> m_synth_buses{};
    u32 m_sample_rate = kDefaultAudioSampleRateHz;
    u32 m_channels = kDefaultAudioChannels;
    Vec3 m_listener_pos{0.0f};
    Vec3 m_listener_right{1.0f, 0.0f, 0.0f};
};

} // namespace client
