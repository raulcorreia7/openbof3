#include <engine/client/audio.hpp>

#include <algorithm>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL_audio.h>
  #include <SDL3/SDL_init.h>
#endif

namespace client {

bool SoundWorld::OpenSdlStream() {
#if defined(ENGINE_HAS_SDL3)
    CloseSdlStream();
    m_sdl_audio_inited = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (!m_sdl_audio_inited) return false;

    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = static_cast<int>(m_channels);
    spec.freq = static_cast<int>(m_sample_rate);

    auto callback = [](void* userdata, SDL_AudioStream* stream, int additional_amount, int /*total_amount*/) {
        auto* self = static_cast<SoundWorld*>(userdata);
        if (self == nullptr || stream == nullptr || additional_amount <= 0) return;
        const usize channels = std::max<usize>(self->m_channels, 1u);
        const usize frame_bytes = channels * sizeof(f32);
        const usize max_frames = self->m_sdl_callback_scratch.size() / channels;
        if (max_frames == 0u) return;

        auto remaining_bytes = static_cast<usize>(additional_amount);
        while (remaining_bytes >= frame_bytes) {
            const usize req_frames = remaining_bytes / frame_bytes;
            const u32 chunk_frames = static_cast<u32>(std::min<usize>(req_frames, max_frames));
            self->RenderAudioFrames(self->m_sdl_callback_scratch.data(), chunk_frames, self->m_channels);
            const usize chunk_bytes = static_cast<usize>(chunk_frames) * frame_bytes;
            if (!SDL_PutAudioStreamData(stream, self->m_sdl_callback_scratch.data(), static_cast<int>(chunk_bytes))) {
                self->m_xrun_count.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            remaining_bytes -= chunk_bytes;
        }
    };

    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, callback, this);
    m_sdl_stream = stream;
    if (!stream || !SDL_ResumeAudioStreamDevice(stream)) {
        CloseSdlStream();
        return false;
    }
    return true;
#else
    return false;
#endif
}

void SoundWorld::CloseSdlStream() noexcept {
#if defined(ENGINE_HAS_SDL3)
    if (m_sdl_stream != nullptr) {
        SDL_DestroyAudioStream(static_cast<SDL_AudioStream*>(m_sdl_stream));
        m_sdl_stream = nullptr;
    }
    if (m_sdl_audio_inited) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        m_sdl_audio_inited = false;
    }
#endif
}

} // namespace client
