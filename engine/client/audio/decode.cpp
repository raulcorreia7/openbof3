#include <engine/client/audio/audio.hpp>

#include <cstring>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
  #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

#define MA_NO_DEVICE_IO
#define MA_NO_THREADING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#include <miniaudio.h>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

namespace client {

Expected<AudioClip, Str> DecodeAudioMemory(ByteSpan encoded_bytes, u32 target_sample_rate, u32 target_channels) {
    if (encoded_bytes.empty() || target_sample_rate == 0 || target_channels == 0) {
        return std::unexpected(Str("invalid audio decode parameters"));
    }

    const ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, target_channels, target_sample_rate);
    ma_decoder decoder{};
    if (ma_decoder_init_memory(encoded_bytes.data(), encoded_bytes.size(), &cfg, &decoder) != MA_SUCCESS) {
        return std::unexpected(Str("miniaudio failed to decode audio memory"));
    }

    AudioClip clip{};
    clip.sample_rate = target_sample_rate;
    clip.channels = target_channels;

    constexpr ma_uint64 kMaxPreallocSampleRateHz = 48000u;
    constexpr ma_uint64 kMaxPreallocDurationSec = 600u;
    ma_uint64 total_frames = 0;
    if (ma_decoder_get_length_in_pcm_frames(&decoder, &total_frames) == MA_SUCCESS && total_frames > 0 &&
        total_frames <= kMaxPreallocSampleRateHz * kMaxPreallocDurationSec) {
        clip.pcm_interleaved.reserve(static_cast<usize>(total_frames) * target_channels);
    }

    // Decode directly into clip.pcm_interleaved (zero intermediate chunk double-copy).
    constexpr usize kChunkFrames = 4096;
    const usize chunk_samples = kChunkFrames * target_channels;
    for (;;) {
        const usize prev_size = clip.pcm_interleaved.size();
        clip.pcm_interleaved.resize(prev_size + chunk_samples);
        ma_uint64 frames_read = 0;
        const ma_result res =
            ma_decoder_read_pcm_frames(&decoder, clip.pcm_interleaved.data() + prev_size, kChunkFrames, &frames_read);
        clip.pcm_interleaved.resize(prev_size + static_cast<usize>(frames_read) * target_channels);
        if (res != MA_SUCCESS || frames_read < kChunkFrames) {
            break;
        }
    }

    ma_decoder_uninit(&decoder);
    return clip;
}

} // namespace client
