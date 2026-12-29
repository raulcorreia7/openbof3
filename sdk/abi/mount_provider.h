#ifndef SDK_CONTRACT_MOUNT_PROVIDER_H
#define SDK_CONTRACT_MOUNT_PROVIDER_H

/* Pure C11 pluggable asset-provider contract for the asset pipeline.
 * Allows optional legacy disc decoders or custom archive formats to mount
 * virtual paths symmetrically alongside modern mod packs and directories. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) || defined(__CYGWIN__)
  #define SDK_MOUNT_PROVIDER_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
  #define SDK_MOUNT_PROVIDER_EXPORT __attribute__((visibility("default")))
#else
  #define SDK_MOUNT_PROVIDER_EXPORT
#endif

#define MOUNT_PROVIDER_ABI_VERSION 1u
#define MOUNT_PROVIDER_CAP_STAT (UINT64_C(1) << 0)
#define MOUNT_PROVIDER_CAP_LIST (UINT64_C(1) << 1)

typedef struct SdkDecodedAsset {
    uint32_t struct_size;
    const char* format_id;
    uint32_t width;
    uint32_t height;
    uint32_t channels;
    uint32_t sample_rate;
    uint8_t* payload;
    size_t payload_size;
} SdkDecodedAsset;

typedef struct SdkMountProviderApi {
    uint32_t abi_version;
    uint32_t struct_size;
    const char* provider_id;

    bool (*probe)(const char* source_path);
    void* (*mount)(const char* source_path, const void* host_services);
    void (*unmount)(void* mount_ctx);

    bool (*exists)(void* mount_ctx, const char* virtual_path, size_t path_len);
    bool (*read_virtual)(void* mount_ctx, const char* virtual_path, size_t path_len, uint8_t** out_bytes,
                         size_t* out_len);
    void (*free_bytes)(void* mount_ctx, uint8_t* bytes);

    /* Optional decoder translating provider-specific bytes into RGBA/PCM/mesh payloads. */
    bool (*decode_asset)(void* mount_ctx, const char* format_id, const uint8_t* raw, size_t raw_len,
                         SdkDecodedAsset* out_asset);
    void (*free_decoded_asset)(void* mount_ctx, SdkDecodedAsset* asset);

    /* Optional v1 tail extensions (guarded by struct_size + capabilities bits). */
    uint64_t capabilities;
    bool (*stat_virtual)(void* mount_ctx, const char* virtual_path, size_t path_len, uint64_t* out_size);
    bool (*list_virtual)(void* mount_ctx, const char* prefix, size_t prefix_len, char*** out_paths, size_t* out_count);
    void (*free_list)(void* mount_ctx, char** paths, size_t count);
} SdkMountProviderApi;

typedef const SdkMountProviderApi* (*SdkGetMountProviderFn)(void);

#ifdef __cplusplus
}
#endif

#endif /* SDK_CONTRACT_MOUNT_PROVIDER_H */
