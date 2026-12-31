#include <engine/platform/sdl/audio_device.hpp>

#include <algorithm>
#include <cstring>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL_audio.h>
  #include <SDL3/SDL_hints.h>
  #include <SDL3/SDL_init.h>
#endif

namespace platform {

AudioOutputDevice::~AudioOutputDevice() {
    Close();
}

void AudioOutputDevice::PullFrames(f32* out_interleaved, u32 frames) noexcept {
    if (out_interleaved == nullptr || frames == 0u || m_channels == 0u) return;
    if (m_callback != nullptr) {
        m_callback(m_userdata, out_interleaved, frames, m_channels);
    } else {
        std::memset(out_interleaved, 0, static_cast<usize>(frames) * m_channels * sizeof(f32));
    }
    m_frames_delivered.fetch_add(frames, std::memory_order_release);
}

void AudioOutputDevice::RenderSdlChunk(u32 chunk) noexcept {
    const bool silenced = m_paused.load(std::memory_order_acquire) || m_muted.load(std::memory_order_acquire) ||
                          m_closing.load(std::memory_order_acquire);
    const f32 target_gain = silenced ? 0.0f : 1.0f;
    if (m_output_ramp.IsDecaying()) {
        m_output_ramp.RenderUnderrunInterleaved(m_scratch.data(), chunk, m_channels);
        if (!m_output_ramp.IsDecaying() && target_gain > 0.0f) {
            m_output_ramp.TriggerFadeIn(target_gain);
        }
        return;
    }
    m_output_ramp.SetTarget(target_gain);
    if (!m_output_ramp.IsRamping() && m_output_ramp.CurrentGain() == 0.0f) {
        std::memset(m_scratch.data(), 0, static_cast<usize>(chunk) * m_channels * sizeof(f32));
        return;
    }
    PullFrames(m_scratch.data(), chunk);
    m_output_ramp.ProcessInterleaved(m_scratch.data(), chunk, m_channels);
}

bool AudioOutputDevice::Open(const AudioDeviceConfig& config, AudioPullCallback callback, void* userdata) {
    Close();
    if (callback == nullptr || config.sample_rate == 0u || config.channels == 0u || config.max_block_frames == 0u) {
        return false;
    }

    m_callback = callback;
    m_userdata = userdata;
    m_sample_rate = config.sample_rate;
    m_channels = config.channels;
    m_paused.store(false, std::memory_order_release);
    m_muted.store(false, std::memory_order_release);
    m_closing.store(false, std::memory_order_release);
    m_output_ramp.Configure(m_sample_rate);
    m_output_ramp.TriggerFadeIn(1.0f);
    m_scratch.assign(static_cast<usize>(config.max_block_frames) * config.channels, 0.0f);

#if defined(ENGINE_HAS_SDL3)
    auto open_with_current_driver = [&]() -> bool {
        m_sdl_audio_inited = SDL_InitSubSystem(SDL_INIT_AUDIO);
        if (!m_sdl_audio_inited) return false;

        SDL_AudioSpec spec{};
        spec.format = SDL_AUDIO_F32;
        spec.channels = static_cast<int>(m_channels);
        spec.freq = static_cast<int>(m_sample_rate);

        auto sdl_cb = [](void* ud, SDL_AudioStream* stream, int additional_amount, int /*total_amount*/) {
            auto* self = static_cast<AudioOutputDevice*>(ud);
            if (self == nullptr || stream == nullptr || additional_amount <= 0) return;
            const usize channels = std::max<usize>(self->m_channels, 1u);
            const usize frame_bytes = channels * sizeof(f32);
            const usize max_frames = self->m_scratch.size() / channels;
            if (max_frames == 0u) return;

            auto remaining = static_cast<usize>(additional_amount);
            while (remaining >= frame_bytes) {
                const u32 chunk = static_cast<u32>(std::min<usize>(remaining / frame_bytes, max_frames));
                self->RenderSdlChunk(chunk);
                const usize chunk_bytes = static_cast<usize>(chunk) * frame_bytes;
                if (!SDL_PutAudioStreamData(stream, self->m_scratch.data(), static_cast<int>(chunk_bytes))) {
                    self->m_xrun_count.fetch_add(1u, std::memory_order_relaxed);
                    self->m_output_ramp.BeginUnderrunDecay();
                    return;
                }
                remaining -= chunk_bytes;
            }
        };

        SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, sdl_cb, this);
        m_stream = stream;
        if (stream == nullptr || !SDL_ResumeAudioStreamDevice(stream)) {
            if (m_stream != nullptr) {
                SDL_DestroyAudioStream(static_cast<SDL_AudioStream*>(m_stream));
                m_stream = nullptr;
            }
            if (m_sdl_audio_inited) {
                SDL_QuitSubSystem(SDL_INIT_AUDIO);
                m_sdl_audio_inited = false;
            }
            return false;
        }
        const char* drv = SDL_GetCurrentAudioDriver();
        m_driver_name = (drv != nullptr && *drv != '\0') ? StrView{drv} : StrView{"sdl_audio"};
        return true;
    };

    if (open_with_current_driver()) return true;
    const char* user_hint = SDL_GetHint(SDL_HINT_AUDIO_DRIVER);
    if (user_hint == nullptr || *user_hint == '\0') {
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_NORMAL);
        if (open_with_current_driver()) return true;
    }
    Close();
    return false;
#else
    return false;
#endif
}

void AudioOutputDevice::Close() noexcept {
    m_closing.store(true, std::memory_order_release);
#if defined(ENGINE_HAS_SDL3)
    if (m_stream != nullptr) {
        (void)SDL_PauseAudioStreamDevice(static_cast<SDL_AudioStream*>(m_stream));
        SDL_DestroyAudioStream(static_cast<SDL_AudioStream*>(m_stream));
        m_stream = nullptr;
    }
    if (m_sdl_audio_inited) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        m_sdl_audio_inited = false;
    }
#endif
    m_driver_name = "none";
    m_callback = nullptr;
    m_userdata = nullptr;
}

} // namespace platform
