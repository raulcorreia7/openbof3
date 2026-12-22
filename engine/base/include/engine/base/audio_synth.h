#pragma once

// The owner keeps userdata alive until the last render callback returns.
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENGINE_AUDIO_SYNTH_ABI_VERSION 1u

typedef void (*AudioSynthRenderFn)(void* userdata, float* out_interleaved, uint32_t frames, uint32_t channels,
                                   uint32_t sample_rate);

typedef struct AudioSynthNode {
    uint32_t abi_version;
    uint32_t struct_size;
    const char* node_id;
    void* userdata;
    AudioSynthRenderFn render_fn;
} AudioSynthNode;

#ifdef __cplusplus
}
#endif
