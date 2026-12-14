#pragma once

/* Pure C ABI contract between libengine_sim and any dynamically or statically linked game module. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENGINE_GAME_API_VERSION 1u

typedef void (*EngineGameSystemFn)(void* registry, double dt, void* user_data);
typedef void (*EngineGameSnapshotEmitFn)(void* out_ctx, uint64_t entity_bits, const void* data, size_t size);
typedef void (*EngineGameSnapshotFn)(void* registry, void* out_ctx, EngineGameSnapshotEmitFn emit);
typedef void (*EngineGameRestoreFn)(void* registry, uint64_t entity_bits, const void* data, size_t size);

typedef struct EngineApiV1 {
    uint32_t abi_version;
    uint32_t struct_size;
    void* host;
    void* world;
    void* registry;
    void* meta_ctx;
    void* jobs;
    void* assets;
    void* interner;
    void* rng;
    void* (*alloc_fn)(size_t size, size_t align);
    void (*free_fn)(void* ptr);
    bool (*register_component)(void* host, uint64_t type_id, uint64_t storage_id, const void* schema_desc,
                               EngineGameSnapshotFn snapshot_fn, EngineGameRestoreFn restore_fn);
    bool (*register_system)(void* host, uint8_t phase, uint64_t system_id, EngineGameSystemFn fn, void* user_data,
                            int32_t priority);
    void (*track_connection)(void* host, void* scoped_conn_ptr);
} EngineApiV1;

typedef struct GameApiV1 {
    uint32_t abi_version;
    uint32_t struct_size;
    const char* game_id;
    bool (*on_load)(const EngineApiV1* api, bool is_reload);
    void (*on_unload)(const EngineApiV1* api, bool is_reload);
    void (*on_tick)(const EngineApiV1* api, double dt);
} GameApiV1;

typedef const GameApiV1* (*EngineGameGetApiFn)(void);

#ifdef __cplusplus
}
#endif
