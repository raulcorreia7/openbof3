#include <engine/client/audio.hpp>

#include <algorithm>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL_audio.h>
  #include <SDL3/SDL_init.h>
#endif

namespace engine::audio {

bool AudioEngine::open_sdl_stream() {
#if defined(ENGINE_HAS_SDL3)
    close_sdl_stream();
    sdl_audio_inited_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (!sdl_audio_inited_) return false;

    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = static_cast<int>(channels_);
    spec.freq = static_cast<int>(sample_rate_);

    auto callback = [](void* userdata, SDL_AudioStream* stream, int additional_amount, int /*total_amount*/) {
        auto* self = static_cast<AudioEngine*>(userdata);
        if (self == nullptr || stream == nullptr || additional_amount <= 0) return;
        const usize channels = std::max<usize>(self->channels_, 1u);
        const usize frame_bytes = channels * sizeof(f32);
        const usize max_frames = self->sdl_callback_scratch_.size() / channels;
        if (max_frames == 0u) return;

        auto remaining_bytes = static_cast<usize>(additional_amount);
        while (remaining_bytes >= frame_bytes) {
            const usize req_frames = remaining_bytes / frame_bytes;
            const u32 chunk_frames = static_cast<u32>(std::min<usize>(req_frames, max_frames));
            self->render_audio_frames(self->sdl_callback_scratch_.data(), chunk_frames, self->channels_);
            const usize chunk_bytes = static_cast<usize>(chunk_frames) * frame_bytes;
            if (!SDL_PutAudioStreamData(stream, self->sdl_callback_scratch_.data(), static_cast<int>(chunk_bytes))) {
                self->xrun_count_.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            remaining_bytes -= chunk_bytes;
        }
    };

    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, callback, this);
    sdl_stream_ = stream;
    if (!stream || !SDL_ResumeAudioStreamDevice(stream)) {
        close_sdl_stream();
        return false;
    }
    return true;
#else
    return false;
#endif
}

void AudioEngine::close_sdl_stream() noexcept {
#if defined(ENGINE_HAS_SDL3)
    if (sdl_stream_ != nullptr) {
        SDL_DestroyAudioStream(static_cast<SDL_AudioStream*>(sdl_stream_));
        sdl_stream_ = nullptr;
    }
    if (sdl_audio_inited_) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        sdl_audio_inited_ = false;
    }
#endif
}

} // namespace engine::audio
