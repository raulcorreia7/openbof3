#pragma once

/* Pure flat C ABI contract between libengine_sim and any dynamically or statically linked game module.
 *
 * Design invariant (strict DLL/ABI isolation):
 *   - EngineServices <-> GameModuleApi is strictly flat C ABI: PODs, versioned structs,
 *     function pointers, opaque handles, flat POD event envelopes, and versioned binary
 *     state handover across game.dll/.so/.dylib shadow-copy hot-reload.
 *   - NEVER cross the EngineServices <-> GameModuleApi DLL boundary with entt::registry,
 *     entt::dispatcher, entt::meta_ctx, or C++ STL types. Each module owns its own ECS
 *     and entt::dispatcher internally.
 *   - Legacy EngineApi / GameApi is retained strictly for backward compatibility with
 *     existing modules.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENGINE_GAME_API_VERSION 1u
#define ENGINE_CONTRACT_ABI_VERSION 1u
#define ENGINE_GAME_MODULE_SYMBOL "engine_game_module_get_api"

/* Structured logging channel and level ABI constants (matching engine::core::LogChannel / LogLevel). */
#define ENGINE_LOG_CHANNEL_ENGINE 0u
#define ENGINE_LOG_CHANNEL_RHI 1u
#define ENGINE_LOG_CHANNEL_AUDIO 2u
#define ENGINE_LOG_CHANNEL_VFS 3u
#define ENGINE_LOG_CHANNEL_MODS 4u
#define ENGINE_LOG_CHANNEL_GAME 5u
#define ENGINE_LOG_CHANNEL_FIELD 6u
#define ENGINE_LOG_CHANNEL_BATTLE 7u
#define ENGINE_LOG_CHANNEL_SCENARIO 8u
#define ENGINE_LOG_CHANNEL_HOTRELOAD 9u

#define ENGINE_LOG_LEVEL_TRACE 0u
#define ENGINE_LOG_LEVEL_DEBUG 1u
#define ENGINE_LOG_LEVEL_INFO 2u
#define ENGINE_LOG_LEVEL_WARN 3u
#define ENGINE_LOG_LEVEL_ERROR 4u
#define ENGINE_LOG_LEVEL_OFF 5u

/* EngineServices capability flags. */
#define ENGINE_SERVICE_CAP_NONE 0u
#define ENGINE_SERVICE_CAP_LOGGING (1u << 0u)
#define ENGINE_SERVICE_CAP_ARENA_TLSF (1u << 1u)
#define ENGINE_SERVICE_CAP_POD_EVENTS (1u << 2u)
#define ENGINE_SERVICE_CAP_STATE_HANDOVER (1u << 3u)

#define ENGINE_SERVICE_CAP_INSTANCE_STORAGE (1u << 4u)
#define ENGINE_SERVICE_CAP_INPUT (1u << 5u)
#define ENGINE_SERVICE_CAP_DRAW_2D (1u << 6u)
#define ENGINE_SERVICE_CAP_SYSTEM_REGISTRATION (1u << 7u)
#define ENGINE_SERVICE_CAP_FRAME_HUD (1u << 8u)

/* Simulation phases for EngineServices::register_system (matching engine::sim::SimPhase). */
#define ENGINE_SIM_PHASE_PRE_SIM 0u
#define ENGINE_SIM_PHASE_INPUT 1u
#define ENGINE_SIM_PHASE_SIM 2u
#define ENGINE_SIM_PHASE_RULES 3u
#define ENGINE_SIM_PHASE_PHYSICS 4u
#define ENGINE_SIM_PHASE_POST_SIM 5u
#define ENGINE_SIM_PHASE_RENDER_PREP 6u

typedef void (*EngineSimSystemFn)(double dt, void* user_data);

/* Logical controls after host remapping. */
#define ENGINE_INPUT_NONE (0u)
#define ENGINE_INPUT_UP (1u << 0u)
#define ENGINE_INPUT_DOWN (1u << 1u)
#define ENGINE_INPUT_LEFT (1u << 2u)
#define ENGINE_INPUT_RIGHT (1u << 3u)
#define ENGINE_INPUT_CONFIRM (1u << 4u)
#define ENGINE_INPUT_CANCEL (1u << 5u)
#define ENGINE_INPUT_MENU (1u << 6u)
#define ENGINE_INPUT_AUX_WEST (1u << 17u)
#define ENGINE_INPUT_AUX_NORTH (1u << 8u)
#define ENGINE_INPUT_SAVE (1u << 9u)
#define ENGINE_INPUT_LOAD (1u << 10u)
#define ENGINE_INPUT_REWIND (1u << 11u)
#define ENGINE_INPUT_RELOAD (1u << 12u)
#define ENGINE_INPUT_NEXT (1u << 13u)
#define ENGINE_INPUT_PREVIOUS (1u << 14u)
#define ENGINE_INPUT_ACTION (1u << 18u)
#define ENGINE_INPUT_LEADER (1u << 19u)
#define ENGINE_INPUT_LEFT_TRIGGER (1u << 20u)
#define ENGINE_INPUT_RIGHT_TRIGGER (1u << 21u)
#define ENGINE_INPUT_SELECT (1u << 22u)
#define ENGINE_INPUT_LEFT_STICK (1u << 23u)
#define ENGINE_INPUT_RIGHT_STICK (1u << 24u)

typedef struct EngineGameInput {
    uint32_t held_mask, pressed_mask;
    float move_x, move_y;
    uint32_t width, height; /* Zero for simulation without a display. */
} EngineGameInput;

typedef struct EngineColor {
    float r, g, b, a; /* Straight alpha, components in [0, 1]. */
} EngineColor;

typedef struct EngineQuad {
    float x, y, w, h; /* Normalized, top-left origin. Offscreen positions are valid. */
    EngineColor color;
    uint32_t layer;
} EngineQuad;

typedef struct EngineDrawList {
    EngineColor clear_color;
    const EngineQuad* quads;
    size_t quad_count;
} EngineDrawList;

typedef struct EnginePoint2D {
    float x, y;
} EnginePoint2D;

typedef struct EngineTriangle2D {
    EnginePoint2D a, b, c;
    EngineColor color;
    uint32_t layer;
} EngineTriangle2D;

typedef struct EngineLabel2D {
    float x, y, height;
    const char* text;
    EngineColor color;
    uint32_t layer;
} EngineLabel2D;

typedef struct EngineCounter {
    const char* name;
    size_t value;
} EngineCounter;

/* Optional HUD overlay, triangles, and host telemetry submitted after draw_2d. */
typedef struct EngineFrameHud {
    const EngineTriangle2D* triangles;
    size_t triangle_count;
    const EngineLabel2D* labels;
    size_t label_count;
    const char* active_mode;
    const char* status_banner;
    const char* location;
    float pos_x, pos_y, pos_z;
    const EngineCounter* counters;
    size_t counter_count;
} EngineFrameHud;

/* GameModuleApi capability flags. */
#define ENGINE_GAME_MODULE_FLAG_NONE 0u
#define ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE (1u << 0u)
#define ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER (1u << 1u)
#define ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT (1u << 2u)

/* Pure C POD memory telemetry snapshot for the 5-tier arena + TLSF allocators. */
typedef struct EngineMemoryTelemetry {
    uint64_t frame_index;
    size_t frame_used;
    size_t frame_committed;
    size_t frame_high_water;
    size_t previous_frame_used;
    uint64_t scene_generation;
    size_t scene_used;
    size_t scene_committed;
    size_t scene_high_water;
    size_t tlsf_used;
    size_t tlsf_capacity;
    size_t tlsf_live_blocks;
} EngineMemoryTelemetry;

/* Flat C POD event bridge handles & callback (zero EnTT/STL/RTTI across DLL boundary). */
typedef uint64_t EngineEventSubHandle;
typedef void (*EnginePodEventFn)(uint64_t event_type_id, const void* payload, size_t payload_size, void* user_data);

/* Versioned opaque state handover across native game module hot-reload. */
typedef bool (*EngineStateWriteFn)(void* out_ctx, uint32_t schema_version, const void* data, size_t size);

typedef struct EngineStateWriter {
    void* ctx;
    EngineStateWriteFn write;
} EngineStateWriter;

typedef struct EngineStateView {
    uint32_t schema_version;
    uint32_t reserved;
    const void* data;
    size_t size;
} EngineStateView;

/* Versioned engine-to-game service table (strictly flat C ABI — opaque host handle + C function pointers). */
typedef struct EngineServices {
    uint32_t abi_version;
    uint32_t struct_size;
    uint32_t capability_flags;
    uint32_t reserved;
    void* host;
    void* (*heap_alloc)(size_t size, size_t align);
    void (*heap_free)(void* ptr);
    void* (*frame_alloc)(void* host, size_t size, size_t align);
    void* (*scene_alloc)(void* host, size_t size, size_t align);
    void (*scene_reset)(void* host, const char* scene_name, bool decommit_excess);
    void* (*tlsf_alloc)(void* host, size_t size, size_t align);
    void (*tlsf_free)(void* host, void* ptr);
    bool (*memory_telemetry)(void* host, EngineMemoryTelemetry* out_telemetry);
    void (*log_write)(uint8_t channel, uint8_t level, const char* file, uint32_t line, const char* message);
    bool (*log_should_emit)(uint8_t channel, uint8_t level);
    bool (*emit_event)(void* host, uint64_t event_type_id, const void* payload, size_t payload_size);
    bool (*trigger_event)(void* host, uint64_t event_type_id, const void* payload, size_t payload_size);
    EngineEventSubHandle (*subscribe_event)(void* host, uint64_t event_type_id, EnginePodEventFn fn, void* user_data);
    void (*unsubscribe_event)(void* host, EngineEventSubHandle handle);
    uint64_t (*frame_index)(void* host);
    uint64_t (*rng_next_u64)(void* host, uint64_t stream_id);

    /* Optional tail. Only call from the module thread. The host owns one
     * zero-filled block per activation. Request the same size and alignment
     * on every call. Destroy nontrivial objects in on_unload before release. */
    void* (*instance_storage)(void* host, size_t size, size_t alignment);
    bool (*read_input)(void* host, EngineGameInput* out);
    /* Submit from on_tick or on_render_extract after activation. The host
     * copies the complete frame. Failure preserves the previous frame. */
    bool (*draw_2d)(void* host, const EngineDrawList* frame);
    /* Optional tail: flat C system registration into the host PhaseScheduler.
     * Systems registered here are automatically removed before module unload. */
    bool (*register_system)(void* host, uint8_t phase, const char* system_id, EngineSimSystemFn fn, void* user_data,
                            int32_t priority);
    /* Optional tail: submit triangles, HUD labels, and telemetry counters after draw_2d.
     * The host copies all arrays and strings; failure preserves previous HUD data. */
    bool (*submit_hud)(void* host, const EngineFrameHud* hud);
} EngineServices;

/* Versioned game-to-engine module contract with explicit state schema versioning and handover. */
typedef struct GameModuleApi {
    uint32_t abi_version;
    uint32_t struct_size;
    uint32_t state_schema_version;
    uint32_t flags;
    const char* game_id;
    const char* game_version;
    bool (*on_load)(const EngineServices* services, bool is_reload);
    void (*on_quiesce)(const EngineServices* services, bool is_reload);
    void (*on_unload)(const EngineServices* services, bool is_reload);
    void (*on_tick)(const EngineServices* services, double dt);
    void (*on_render_extract)(const EngineServices* services, double alpha);
    bool (*serialize_state)(const EngineServices* services, const EngineStateWriter* writer);
    bool (*deserialize_state)(const EngineServices* services, const EngineStateView* state);
} GameModuleApi;

typedef const GameModuleApi* (*EngineGameModuleGetApiFn)(void);

/* Legacy compatible engine/game ABI (retained unchanged for existing modules). */
typedef void (*EngineGameSystemFn)(void* registry, double dt, void* user_data);
typedef void (*EngineGameSnapshotEmitFn)(void* out_ctx, uint64_t entity_bits, const void* data, size_t size);
typedef void (*EngineGameSnapshotFn)(void* registry, void* out_ctx, EngineGameSnapshotEmitFn emit);
typedef void (*EngineGameRestoreFn)(void* registry, uint64_t entity_bits, const void* data, size_t size);

typedef struct EngineApi {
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
} EngineApi;

typedef struct GameApi {
    uint32_t abi_version;
    uint32_t struct_size;
    const char* game_id;
    bool (*on_load)(const EngineApi* api, bool is_reload);
    void (*on_unload)(const EngineApi* api, bool is_reload);
    void (*on_tick)(const EngineApi* api, double dt);
} GameApi;

typedef const GameApi* (*EngineGameGetApiFn)(void);

static inline bool engine_validate_services_abi(const EngineServices* services) {
    return services && services->abi_version == ENGINE_CONTRACT_ABI_VERSION &&
           services->struct_size >= (uint32_t)offsetof(EngineServices, instance_storage) && services->host;
}

/* Probe before accessing the optional services on an older host. */
static inline bool engine_supports_play(const EngineServices* services) {
    const uint32_t required =
        ENGINE_SERVICE_CAP_INSTANCE_STORAGE | ENGINE_SERVICE_CAP_INPUT | ENGINE_SERVICE_CAP_DRAW_2D;
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, draw_2d) + sizeof(services->draw_2d) &&
           (services->capability_flags & required) == required && services->instance_storage && services->read_input &&
           services->draw_2d;
}

static inline bool engine_supports_system_registration(const EngineServices* services) {
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, register_system) + sizeof(services->register_system) &&
           (services->capability_flags & ENGINE_SERVICE_CAP_SYSTEM_REGISTRATION) != 0u && services->register_system;
}

static inline bool engine_supports_frame_hud(const EngineServices* services) {
    return engine_validate_services_abi(services) &&
           services->struct_size >= offsetof(EngineServices, submit_hud) + sizeof(services->submit_hud) &&
           (services->capability_flags & ENGINE_SERVICE_CAP_FRAME_HUD) != 0u && services->submit_hud;
}

static inline bool engine_validate_game_module_abi(const GameModuleApi* module_api) {
    return module_api && module_api->abi_version == ENGINE_CONTRACT_ABI_VERSION &&
           module_api->struct_size >= (uint32_t)sizeof(GameModuleApi) && module_api->game_id &&
           module_api->game_id[0] != '\0';
}

static inline bool engine_validate_legacy_game_abi(const GameApi* api) {
    return api && api->abi_version == ENGINE_GAME_API_VERSION && api->struct_size >= (uint32_t)sizeof(GameApi) &&
           api->game_id && api->game_id[0] != '\0';
}

#ifdef __cplusplus
}
#endif
