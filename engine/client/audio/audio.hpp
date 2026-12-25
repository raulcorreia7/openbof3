#pragma once

// Lock-free 3D audio mixer, SPSC command ring buffer (zero RT-thread allocations/mutexes),
// C-ABI AudioSynthNode custom DSP hook, WAV/FLAC/OGG decoding via miniaudio,
// portable auto-vectorized stereo mixing, and optional SDL_AudioStream output seam.

#include <engine/core/audio_clip.hpp>
#include <engine/core/audio_synth.h>
#include <engine/core/math.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/memory/spsc_ring.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <atomic>
#include <cstdint>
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
inline constexpr usize kVoiceMeterSlots = 24u;

enum class ReverbMode : u8 {
    Bypass = 0,   // Default hardware-parity mode (existing SetReverbEnabled comb toggle untouched)
    StudioHd = 1, // Opt-in 8x8 Hadamard Feedback Delay Network (FDN) studio reverb
};

struct AudioMeterSnapshot {
    std::array<f32, kVoiceMeterSlots> voice_levels{};
    u32 active_voices = 0u;
    bool reverb_enabled = false;
    ReverbMode reverb_mode = ReverbMode::Bypass;
};

struct VoiceHandle {
    u32 id = 0;

    [[nodiscard]] constexpr bool Valid() const noexcept { return id != 0u; }
    [[nodiscard]] explicit constexpr operator bool() const noexcept { return Valid(); }
    [[nodiscard]] constexpr bool operator==(const VoiceHandle&) const noexcept = default;
};

// Decodes WAV / FLAC / OGG / MP3 from memory into interleaved float32 PCM via miniaudio.
[[nodiscard]] Expected<AudioClip, Str> DecodeAudioMemory(ByteSpan encoded_bytes,
                                                         u32 target_sample_rate = kDefaultAudioSampleRateHz,
                                                         u32 target_channels = kDefaultAudioChannels);

// Add interleaved stereo frames with independent gains. Source and destination must not overlap.
void MixAddStereoSimd(f32* dst, const f32* src, usize frame_count, f32 gain_l, f32 gain_r) noexcept;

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
    // Toggles the pre-allocated stereo feedback comb reverb send with a click-free wet ramp.
    void SetReverbEnabled(bool enabled) noexcept;
    [[nodiscard]] bool ReverbEnabled() const noexcept { return m_reverb_enabled.load(std::memory_order_acquire); }
    // Selects between default Bypass (hardware-parity comb toggle) and opt-in 8x8 Hadamard FDN StudioHd reverb.
    void SetReverbMode(ReverbMode mode) noexcept;
    [[nodiscard]] ReverbMode GetReverbMode() const noexcept { return m_reverb_mode.load(std::memory_order_acquire); }
    [[nodiscard]] bool SetListener(Vec3 position, Vec3 right_axis) noexcept;
    [[nodiscard]] bool AttachSynthNode(const AudioSynthNode& node) noexcept;
    [[nodiscard]] bool DetachSynthNode() noexcept;
    // Lock-free atomic master/SFX bus gains and mono downmix toggle (safe to call from game thread).
    void SetBusMix(f32 master_gain, f32 sfx_gain, bool mono) noexcept;

    // Real-time audio callback: ZERO heap allocations, ZERO mutexes, ZERO syscalls.
    void RenderAudioFrames(f32* out_interleaved, u32 frames, u32 channels) noexcept;

    // Optional SDL3 SDL_AudioStream output seam delegated to platform::AudioOutputDevice.
    [[nodiscard]] bool OpenSdlStream();
    void CloseSdlStream() noexcept;
    [[nodiscard]] bool IsSdlStreamOpen() const noexcept;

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
        snap.reverb_mode = m_reverb_mode.load(std::memory_order_relaxed);
        return snap;
    }

private:
    static constexpr usize kReverbDelayFrames = 2048u;

    enum class CmdKind : u8 {
        PlayVoice = 0,
        SetListener,
        AttachSynth,
        DetachSynth,
        SetVoiceAutoVol,
        SetVoiceAutoPan,
        SetVoicePitchRatio,
        SetVoicePan,
    };

    struct AudioCommand {
        CmdKind kind = CmdKind::PlayVoice;
        VoiceHandle handle{};
        const AudioClip* clip = nullptr;
        Vec3 pos{0.0f};
        Vec3 right{1.0f, 0.0f, 0.0f};
        f32 gain = 1.0f;
        f32 target_value = 0.0f;
        f32 duration_sec = 0.0f;
        bool looping = false;
        AudioSynthNode synth{};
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

    struct FdnReverbState;

    [[nodiscard]] VoiceHandle AllocateVoiceHandle() noexcept;
    void DrainCommandsRt() noexcept;
    void ApplyReverbRt(f32* out_interleaved, u32 frames, u32 channels) noexcept;
    void ApplyFdnReverbRt(f32* out_interleaved, u32 frames, u32 channels, bool active_request) noexcept;

    SPSCRingBuffer<AudioCommand, kAudioCommandRingCapacity> m_cmd_ring{};
    std::atomic<u32> m_next_voice_id{1};
    std::atomic<u64> m_xrun_count{0};
    std::atomic<u64> m_rendered_frames{0};
    std::atomic<u64> m_audible_frames{0};
    std::atomic<f32> m_master_gain{1.0f};
    std::atomic<f32> m_sfx_gain{1.0f};
    std::atomic<bool> m_mono{false};
    std::atomic<bool> m_reverb_enabled{false};
    std::atomic<ReverbMode> m_reverb_mode{ReverbMode::Bypass};
    std::array<std::atomic<f32>, kVoiceMeterSlots> m_voice_levels{};
    std::atomic<u32> m_active_voice_count{0u};
    std::unique_ptr<platform::AudioOutputDevice> m_output_device;
    std::vector<Voice> m_voices;
    std::vector<f32> m_synth_scratch;
    ReverbCombState m_reverb{};
    core::HeapBox<FdnReverbState> m_fdn_reverb;
    AudioSynthNode m_active_synth{};
    u32 m_sample_rate = kDefaultAudioSampleRateHz;
    u32 m_channels = kDefaultAudioChannels;
    Vec3 m_listener_pos{0.0f};
    Vec3 m_listener_right{1.0f, 0.0f, 0.0f};
    bool m_has_synth = false;
};

} // namespace client
