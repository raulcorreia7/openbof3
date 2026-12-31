#pragma once

#include <engine/core/audio_ramp.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <atomic>
#include <vector>

namespace platform {

using core::f32;
using core::StrView;
using core::u32;
using core::u64;
using core::usize;

inline constexpr u32 kDefaultAudioSampleRateHz = 48000u;
inline constexpr u32 kDefaultAudioChannels = 2u;
inline constexpr u32 kDefaultAudioMaxBlockFrames = 2048u;

using AudioPullCallback = void (*)(void* userdata, f32* out_interleaved, u32 frames, u32 channels) noexcept;

struct AudioDeviceConfig {
    u32 sample_rate = kDefaultAudioSampleRateHz;
    u32 channels = kDefaultAudioChannels;
    u32 max_block_frames = kDefaultAudioMaxBlockFrames;
};

// SDL_AudioStream pull-callback audio output device (header remains 100% SDL-free).
class AudioOutputDevice {
public:
    AudioOutputDevice() = default;
    ~AudioOutputDevice();

    AudioOutputDevice(const AudioOutputDevice&) = delete;
    AudioOutputDevice& operator=(const AudioOutputDevice&) = delete;

    [[nodiscard]] bool Open(const AudioDeviceConfig& config, AudioPullCallback callback, void* userdata);
    void Close() noexcept;
    [[nodiscard]] bool IsOpen() const noexcept { return m_stream != nullptr; }

    void SetPaused(bool paused) noexcept { m_paused.store(paused, std::memory_order_release); }
    [[nodiscard]] bool IsPaused() const noexcept { return m_paused.load(std::memory_order_acquire); }
    void SetMuted(bool muted) noexcept { m_muted.store(muted, std::memory_order_release); }
    [[nodiscard]] bool IsMuted() const noexcept { return m_muted.load(std::memory_order_acquire); }

    // Pulls one block through the registered callback (useful for headless testing).
    void PullFrames(f32* out_interleaved, u32 frames) noexcept;

    [[nodiscard]] u32 SampleRate() const noexcept { return m_sample_rate; }
    [[nodiscard]] u32 Channels() const noexcept { return m_channels; }
    [[nodiscard]] StrView DriverName() const noexcept { return m_driver_name; }
    [[nodiscard]] u64 XrunCount() const noexcept { return m_xrun_count.load(std::memory_order_acquire); }
    [[nodiscard]] u64 FramesDelivered() const noexcept { return m_frames_delivered.load(std::memory_order_acquire); }

private:
    void RenderSdlChunk(u32 chunk) noexcept;
    void* m_stream = nullptr;
    bool m_sdl_audio_inited = false;
    StrView m_driver_name = "none";
    AudioPullCallback m_callback = nullptr;
    void* m_userdata = nullptr;
    u32 m_sample_rate = kDefaultAudioSampleRateHz;
    u32 m_channels = kDefaultAudioChannels;
    std::vector<f32> m_scratch;
    core::audio::CosineRampEnvelope m_output_ramp{};
    std::atomic<bool> m_paused{false};
    std::atomic<bool> m_muted{false};
    std::atomic<bool> m_closing{false};
    std::atomic<u64> m_xrun_count{0};
    std::atomic<u64> m_frames_delivered{0};
};

} // namespace platform
