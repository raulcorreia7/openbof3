#include <engine/client/audio.hpp>

#include <array>
#include <cstring>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
  #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

#include <miniaudio.h>

#if defined(ENGINE_HAS_LIBVORBIS) || defined(ENGINE_HAS_LIBOPUS)
  #ifndef MA_ZERO_MEMORY
    #define MA_ZERO_MEMORY(p, sz) std::memset((p), 0, (sz))
  #endif
  #ifndef MA_ZERO_OBJECT
    #define MA_ZERO_OBJECT(p) MA_ZERO_MEMORY((p), sizeof(*(p)))
  #endif
  #define MINIAUDIO_IMPLEMENTATION
  #if defined(ENGINE_HAS_LIBVORBIS)
    #include <miniaudio_libvorbis.h>
  #endif
  #if defined(ENGINE_HAS_LIBOPUS)
    #include <miniaudio_libopus.h>
  #endif
  #undef MINIAUDIO_IMPLEMENTATION
#endif

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

namespace client {

namespace {

#if defined(ENGINE_HAS_LIBVORBIS)
ma_result VorbisBackendInit(void*, ma_read_proc on_read, ma_seek_proc on_seek, ma_tell_proc on_tell,
                            void* read_seek_tell_ud, const ma_decoding_backend_config* cfg,
                            const ma_allocation_callbacks* alloc_cb, ma_data_source** out_backend) {
    auto* vorbis = static_cast<ma_libvorbis*>(ma_malloc(sizeof(ma_libvorbis), alloc_cb));
    if (vorbis == nullptr) return MA_OUT_OF_MEMORY;
    const ma_result res = ma_libvorbis_init(on_read, on_seek, on_tell, read_seek_tell_ud, cfg, alloc_cb, vorbis);
    if (res != MA_SUCCESS) {
        ma_free(vorbis, alloc_cb);
        return res;
    }
    *out_backend = vorbis;
    return MA_SUCCESS;
}

void VorbisBackendUninit(void*, ma_data_source* backend, const ma_allocation_callbacks* alloc_cb) {
    auto* vorbis = static_cast<ma_libvorbis*>(backend);
    ma_libvorbis_uninit(vorbis, alloc_cb);
    ma_free(vorbis, alloc_cb);
}

// Non-const because ma_decoder_config::ppCustomBackendVTables expects ma_decoding_backend_vtable**.
ma_decoding_backend_vtable g_vorbis_vtable = {
    VorbisBackendInit, nullptr, nullptr, nullptr, VorbisBackendUninit,
};
#endif

#if defined(ENGINE_HAS_LIBOPUS)
ma_result OpusBackendInit(void*, ma_read_proc on_read, ma_seek_proc on_seek, ma_tell_proc on_tell,
                          void* read_seek_tell_ud, const ma_decoding_backend_config* cfg,
                          const ma_allocation_callbacks* alloc_cb, ma_data_source** out_backend) {
    auto* opus = static_cast<ma_libopus*>(ma_malloc(sizeof(ma_libopus), alloc_cb));
    if (opus == nullptr) return MA_OUT_OF_MEMORY;
    const ma_result res = ma_libopus_init(on_read, on_seek, on_tell, read_seek_tell_ud, cfg, alloc_cb, opus);
    if (res != MA_SUCCESS) {
        ma_free(opus, alloc_cb);
        return res;
    }
    *out_backend = opus;
    return MA_SUCCESS;
}

void OpusBackendUninit(void*, ma_data_source* backend, const ma_allocation_callbacks* alloc_cb) {
    auto* opus = static_cast<ma_libopus*>(backend);
    ma_libopus_uninit(opus, alloc_cb);
    ma_free(opus, alloc_cb);
}

// Non-const because ma_decoder_config::ppCustomBackendVTables expects ma_decoding_backend_vtable**.
ma_decoding_backend_vtable g_opus_vtable = {
    OpusBackendInit, nullptr, nullptr, nullptr, OpusBackendUninit,
};
#endif

} // namespace

Expected<AudioClip, Str> DecodeAudioMemory(ByteSpan encoded_bytes, u32 target_sample_rate, u32 target_channels) {
    if (encoded_bytes.empty() || target_sample_rate == 0 || target_channels == 0) {
        return std::unexpected(Str("invalid audio decode parameters"));
    }

    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, target_channels, target_sample_rate);
    std::array<ma_decoding_backend_vtable*, 2> custom_vtables{};
    ma_uint32 custom_count = 0;
#if defined(ENGINE_HAS_LIBOPUS)
    custom_vtables[custom_count++] = &g_opus_vtable;
#endif
#if defined(ENGINE_HAS_LIBVORBIS)
    custom_vtables[custom_count++] = &g_vorbis_vtable;
#endif
    if (custom_count > 0u) {
        cfg.ppCustomBackendVTables = custom_vtables.data();
        cfg.customBackendCount = custom_count;
    }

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
