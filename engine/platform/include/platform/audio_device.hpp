#pragma once

#include <engine/base/scalars.hpp>

#include <atomic>
#include <vector>

namespace platform {

using core::f32;
using core::u32;
using core::u64;
using core::usize;

inline constexpr u32 kDefaultAudioSampleRateHz = 48000u;
inline constexpr u32 kDefaultAudioChannels = 2u;
inline constexpr u32 kDefaultAudioMaxBlockFrames = 2048u;
inline constexpr f32 kDefaultDrcThresholdDb = -6.0f;
inline constexpr f32 kDefaultDrcRatio = 4.0f;
inline constexpr f32 kDefaultDrcKneeDb = 6.0f;
inline constexpr f32 kDefaultDrcAttackMs = 5.0f;
inline constexpr f32 kDefaultDrcReleaseMs = 80.0f;
inline constexpr f32 kDefaultDrcMakeupDb = 0.0f;

struct DrcConfig {
    bool enabled = true;
    f32 threshold_db = kDefaultDrcThresholdDb;
    f32 ratio = kDefaultDrcRatio;
    f32 knee_db = kDefaultDrcKneeDb;
    f32 attack_ms = kDefaultDrcAttackMs;
    f32 release_ms = kDefaultDrcReleaseMs;
    f32 makeup_gain_db = kDefaultDrcMakeupDb;
};

// Real-time safe stereo/multi-channel soft-knee dynamic range compressor.
// Zero heap allocations, zero mutexes, zero syscalls in ProcessInPlace().
class DynamicRangeCompressor {
public:
    explicit DynamicRangeCompressor(u32 sample_rate = kDefaultAudioSampleRateHz, DrcConfig config = {}) noexcept;

    void Configure(u32 sample_rate, DrcConfig config) noexcept;
    void Reset() noexcept;
    void ProcessInPlace(f32* interleaved, u32 frames, u32 channels) noexcept;

    [[nodiscard]] const DrcConfig& Config() const noexcept { return m_config; }
    [[nodiscard]] f32 CurrentGainLinear() const noexcept { return m_current_gain; }

private:
    DrcConfig m_config{};
    u32 m_sample_rate = kDefaultAudioSampleRateHz;
    f32 m_attack_coeff = 0.0f;
    f32 m_release_coeff = 0.0f;
    f32 m_makeup_linear = 1.0f;
    f32 m_env_db = 0.0f;
    f32 m_current_gain = 1.0f;
};

using AudioPullCallback = void (*)(void* userdata, f32* out_interleaved, u32 frames, u32 channels) noexcept;

struct AudioDeviceConfig {
    u32 sample_rate = kDefaultAudioSampleRateHz;
    u32 channels = kDefaultAudioChannels;
    u32 max_block_frames = kDefaultAudioMaxBlockFrames;
    DrcConfig drc{};
};

// SDL_AudioStream pull-callback audio output device with integrated RT-safe DRC.
// Header remains 100% SDL-free.
class AudioOutputDevice {
public:
    AudioOutputDevice() = default;
    ~AudioOutputDevice();

    AudioOutputDevice(const AudioOutputDevice&) = delete;
    AudioOutputDevice& operator=(const AudioOutputDevice&) = delete;

    [[nodiscard]] bool Open(const AudioDeviceConfig& config, AudioPullCallback callback, void* userdata);
    void Close() noexcept;
    [[nodiscard]] bool IsOpen() const noexcept { return m_stream != nullptr; }

    // Pulls one block through the registered callback and applies DRC (useful for headless testing).
    void PullFrames(f32* out_interleaved, u32 frames) noexcept;

    void SetDrcEnabled(bool enabled) noexcept;
    [[nodiscard]] bool DrcEnabled() const noexcept { return m_drc_enabled.load(std::memory_order_acquire); }
    [[nodiscard]] u32 SampleRate() const noexcept { return m_sample_rate; }
    [[nodiscard]] u32 Channels() const noexcept { return m_channels; }
    [[nodiscard]] u64 XrunCount() const noexcept { return m_xrun_count.load(std::memory_order_acquire); }
    [[nodiscard]] u64 FramesDelivered() const noexcept { return m_frames_delivered.load(std::memory_order_acquire); }

private:
    void* m_stream = nullptr;
    bool m_sdl_audio_inited = false;
    AudioPullCallback m_callback = nullptr;
    void* m_userdata = nullptr;
    u32 m_sample_rate = kDefaultAudioSampleRateHz;
    u32 m_channels = kDefaultAudioChannels;
    std::vector<f32> m_scratch;
    DynamicRangeCompressor m_drc{};
    std::atomic<bool> m_drc_enabled{true};
    std::atomic<u64> m_xrun_count{0};
    std::atomic<u64> m_frames_delivered{0};
};

} // namespace platform
