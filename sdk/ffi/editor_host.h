#ifndef OPENBOF_EDITOR_HOST_H
#define OPENBOF_EDITOR_HOST_H

/**
 * @file editor_host.h
 * @brief Strict C11 ABI for embedding the engine runtime, Play-In-Editor FSM,
 *        offscreen RGBA viewport capture, reflection JSON inspection, console
 *        commands, metrics, and log streaming in external editor hosts.
 *
 * All functions return explicit status codes instead of throwing exceptions
 * across the shared library boundary. Strings and JSON buffers follow
 * query-size semantics: pass out_buf == NULL and cap == 0 to retrieve the
 * required byte count (including the trailing NUL terminator) in out_written.
 */

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
  #if defined(OPENBOF_EDITOR_HOST_BUILD)
    #define OPENBOF_EDITOR_API __declspec(dllexport)
  #else
    #define OPENBOF_EDITOR_API __declspec(dllimport)
  #endif
#elif defined(__GNUC__) || defined(__clang__)
  #define OPENBOF_EDITOR_API __attribute__((visibility("default")))
#else
  #define OPENBOF_EDITOR_API
#endif

#if defined(__cplusplus)
  #define OPENBOF_EDITOR_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
  #define OPENBOF_EDITOR_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define OPENBOF_EDITOR_ABI_VERSION UINT32_C(1)

#define OPENBOF_EDITOR_CONFIG_FLAG_NONE UINT32_C(0)
#define OPENBOF_EDITOR_CONFIG_FLAG_NO_LOG_SINK (UINT32_C(1) << 0)
#define OPENBOF_EDITOR_CONFIG_FLAG_HEADLESS (UINT32_C(1) << 1)

#define OPENBOF_EDITOR_RELOAD_NONE UINT32_C(0)
#define OPENBOF_EDITOR_RELOAD_SHADERS (UINT32_C(1) << 0)
#define OPENBOF_EDITOR_RELOAD_ASSETS (UINT32_C(1) << 1)
#define OPENBOF_EDITOR_RELOAD_GAME (UINT32_C(1) << 2)
#define OPENBOF_EDITOR_RELOAD_MODS (UINT32_C(1) << 3)
#define OPENBOF_EDITOR_RELOAD_ALL                                                                                      \
    (OPENBOF_EDITOR_RELOAD_SHADERS | OPENBOF_EDITOR_RELOAD_ASSETS | OPENBOF_EDITOR_RELOAD_GAME |                       \
     OPENBOF_EDITOR_RELOAD_MODS)

typedef enum openbof_editor_status { /* NOLINT(performance-enum-size) -- C11 ABI enum layout */
                                     OPENBOF_EDITOR_STATUS_OK = 0,
                                     OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT = 1,
                                     OPENBOF_EDITOR_STATUS_NOT_READY = 2,
                                     OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL = 3,
                                     OPENBOF_EDITOR_STATUS_INVALID_TRANSITION = 4,
                                     OPENBOF_EDITOR_STATUS_LOAD_FAILED = 5,
                                     OPENBOF_EDITOR_STATUS_INTERNAL_ERROR = 6,
                                     OPENBOF_EDITOR_STATUS_NOT_FOUND = 7
} openbof_editor_status_t;

typedef enum openbof_editor_mode { /* NOLINT(performance-enum-size) -- C11 ABI enum layout */
                                   OPENBOF_EDITOR_MODE_EDIT = 0,
                                   OPENBOF_EDITOR_MODE_PLAYING = 1,
                                   OPENBOF_EDITOR_MODE_PAUSED = 2,
                                   OPENBOF_EDITOR_MODE_STEPPING = 3
} openbof_editor_mode_t;

typedef struct openbof_editor_host openbof_editor_host_t;

typedef struct openbof_editor_config {
    uint32_t abi_version;
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t flags;
    uint32_t reserved;
    const char* game_module_path;
    const char* shader_dir;
    const char* const* asset_dirs;
    size_t asset_dir_count;
    const char* const* mod_dirs;
    size_t mod_dir_count;
    const char* profile_dir;
    double fixed_dt_sec;
} openbof_editor_config_t;

typedef struct openbof_editor_input {
    uint32_t held_mask;
    uint32_t pressed_mask;
    float move_x;
    float move_y;
} openbof_editor_input_t;

typedef struct openbof_editor_metrics {
    double frame_time_ms;
    double avg_frame_time_ms;
    uint64_t tick_count;
    uint64_t entity_count;
    uint64_t memory_bytes;
    uint64_t hot_reload_count;
    uint64_t game_reload_generation;
    uint32_t viewport_width;
    uint32_t viewport_height;
    uint32_t mode;
    uint32_t reserved;
} openbof_editor_metrics_t;

OPENBOF_EDITOR_STATIC_ASSERT(offsetof(openbof_editor_config_t, abi_version) == 0U,
                             "openbof_editor_config_t.abi_version offset mismatch");
OPENBOF_EDITOR_STATIC_ASSERT(offsetof(openbof_editor_config_t, struct_size) == 4U,
                             "openbof_editor_config_t.struct_size offset mismatch");
OPENBOF_EDITOR_STATIC_ASSERT(offsetof(openbof_editor_config_t, width) == 8U,
                             "openbof_editor_config_t.width offset mismatch");
OPENBOF_EDITOR_STATIC_ASSERT(offsetof(openbof_editor_config_t, height) == 12U,
                             "openbof_editor_config_t.height offset mismatch");
OPENBOF_EDITOR_STATIC_ASSERT(sizeof(openbof_editor_input_t) == 16U, "openbof_editor_input_t size mismatch");
OPENBOF_EDITOR_STATIC_ASSERT(sizeof(openbof_editor_metrics_t) == 72U, "openbof_editor_metrics_t size mismatch");
OPENBOF_EDITOR_STATIC_ASSERT(offsetof(openbof_editor_metrics_t, tick_count) == 16U,
                             "openbof_editor_metrics_t.tick_count offset mismatch");
OPENBOF_EDITOR_STATIC_ASSERT(offsetof(openbof_editor_metrics_t, mode) == 64U,
                             "openbof_editor_metrics_t.mode offset mismatch");
#if defined(UINTPTR_MAX) && defined(UINT64_MAX) && UINTPTR_MAX == UINT64_MAX
OPENBOF_EDITOR_STATIC_ASSERT(sizeof(openbof_editor_config_t) == 88U, "openbof_editor_config_t size mismatch");
OPENBOF_EDITOR_STATIC_ASSERT(offsetof(openbof_editor_config_t, game_module_path) == 24U,
                             "openbof_editor_config_t.game_module_path offset mismatch");
OPENBOF_EDITOR_STATIC_ASSERT(offsetof(openbof_editor_config_t, fixed_dt_sec) == 80U,
                             "openbof_editor_config_t.fixed_dt_sec offset mismatch");
#endif

/** Returns OPENBOF_EDITOR_ABI_VERSION for the loaded library. */
OPENBOF_EDITOR_API uint32_t openbof_editor_abi_version(void);

/**
 * Creates a new editor host instance in OPENBOF_EDITOR_MODE_EDIT.
 * If config->game_module_path is non-NULL and non-empty, loads the dynamic
 * game module immediately and returns OPENBOF_EDITOR_STATUS_LOAD_FAILED on error.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_create(const openbof_editor_config_t* config,
                                                                 openbof_editor_host_t** out_host);

/** Destroys an editor host instance. Safe to call with NULL. */
OPENBOF_EDITOR_API void openbof_editor_destroy(openbof_editor_host_t* host);

/**
 * Transitions the Play-In-Editor state machine.
 * Entering PLAYING from EDIT captures a world snapshot; returning to EDIT restores it.
 * EDIT -> PAUSED and EDIT -> STEPPING return OPENBOF_EDITOR_STATUS_INVALID_TRANSITION.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_set_mode(openbof_editor_host_t* host, uint32_t mode);

/** Queries the current Play-In-Editor mode. */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_get_mode(const openbof_editor_host_t* host,
                                                                   openbof_editor_mode_t* out_mode);

/**
 * Advances the host by dt_sec seconds.
 * In PLAYING mode runs simulation and game ticks; in STEPPING mode runs one tick
 * and returns to PAUSED; in EDIT or PAUSED mode refreshes render extraction only.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_tick(openbof_editor_host_t* host, double dt_sec);

/**
 * Executes a single fixed simulation tick and lands in OPENBOF_EDITOR_MODE_PAUSED.
 * Returns OPENBOF_EDITOR_STATUS_INVALID_TRANSITION when called from EDIT mode.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_step_frame(openbof_editor_host_t* host);

/**
 * Triggers hot-reload for the selected OPENBOF_EDITOR_RELOAD_* bit flags.
 * Returns OPENBOF_EDITOR_STATUS_NOT_READY if only GAME reload is requested with no module loaded.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_hot_reload(openbof_editor_host_t* host, uint32_t flags);

/**
 * Rasterizes the current render frame directly into caller-provided RGBA8888 storage.
 * Pass out_rgba == NULL and cap == 0 to query viewport dimensions in out_w and out_h.
 * Returns OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL (writing out_w/out_h) if cap is insufficient.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_render_rgba(openbof_editor_host_t* host, uint8_t* out_rgba,
                                                                      size_t cap, uint32_t* out_w, uint32_t* out_h);

/** Updates the host input snapshot consumed by the active game module. */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_set_input(openbof_editor_host_t* host,
                                                                    const openbof_editor_input_t* input);

/**
 * Executes a developer console command and writes the NUL-terminated response.
 * Supports query-size semantics with out_buf == NULL and cap == 0.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_exec_command(openbof_editor_host_t* host, const char* cmd,
                                                                       char* out_buf, size_t cap, size_t* out_written);

/**
 * Serializes the live entity hierarchy as a NUL-terminated JSON array.
 * Supports query-size semantics with out_buf == NULL and cap == 0.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_list_entities_json(const openbof_editor_host_t* host,
                                                                             char* out_buf, size_t cap,
                                                                             size_t* out_written);

/**
 * Serializes a single live entity and its reflected components as NUL-terminated JSON.
 * Supports query-size semantics with out_buf == NULL and cap == 0.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_get_entity_json(const openbof_editor_host_t* host,
                                                                          uint64_t entity_id, char* out_buf, size_t cap,
                                                                          size_t* out_written);

/**
 * Applies reflected component JSON updates to a live entity.
 * Expects {"components":{"ComponentName":{...},...}}. Validates all fields
 * before mutating live entity storage.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_set_entity_json(openbof_editor_host_t* host,
                                                                          uint64_t entity_id, const char* json);

/** Reads current frame timing, tick, entity, memory, and hot-reload metrics. */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_poll_metrics(const openbof_editor_host_t* host,
                                                                       openbof_editor_metrics_t* out_metrics);

/**
 * Drains newly captured console/engine log lines as NUL-terminated newline-delimited text.
 * Query-size (out_buf == NULL, cap == 0) and BUFFER_TOO_SMALL calls peek without draining.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_drain_logs(openbof_editor_host_t* host, char* out_buf,
                                                                     size_t cap, size_t* out_written);

/*
 * Additive bidirectional live-edit commands (backward-compatible with ABI v1).
 * External hosts may resolve these via optional dlsym so older libraries keep loading.
 */

/** Patch a single named component on a live entity using a JSON object payload. */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_set_component_json(openbof_editor_host_t* host,
                                                                             uint64_t entity_id,
                                                                             const char* component_name,
                                                                             const char* component_json);

/** Invalidate and schedule reload of a single logical asset path (or '*' for all). */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_reload_asset(openbof_editor_host_t* host,
                                                                       const char* logical_path);

/** Trigger a named haptic/audio/visual feedback cue preview (intensity in [0.0, 1.0]). */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_trigger_feedback_cue(openbof_editor_host_t* host,
                                                                               const char* cue_name, float intensity,
                                                                               uint32_t duration_ms);

/**
 * Write JSON array of available subsystems and active backends into out_buf.
 * Supports query-size semantics with out_buf == NULL and cap == 0.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_list_subsystems(const openbof_editor_host_t* host,
                                                                          char* out_buf, size_t cap,
                                                                          size_t* out_written);

/** Select an active backend by name for a registered subsystem kind. */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_select_subsystem(openbof_editor_host_t* host,
                                                                           const char* kind, const char* backend_name);

/*
 * Additive full-runtime editor control ABI (strictly backward-compatible with ABI v1).
 * External hosts may resolve these via optional dlsym so older libraries keep loading.
 */

/**
 * Execute a sandboxed Luau script against the live SimWorld and write JSON result
 * ({"ok":true|false,...}) into out_buf. Supports query-size semantics (NULL, 0).
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_exec_script(openbof_editor_host_t* host,
                                                                      const char* luau_source, char* out_buf,
                                                                      size_t cap, size_t* out_written);

/**
 * Spawn a live entity from a JSON prefab object (or "{}" for default Transform).
 * Writes the created entity id to out_entity_id.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_spawn_entity(openbof_editor_host_t* host,
                                                                       const char* prefab_json,
                                                                       uint64_t* out_entity_id);

/** Destroy a live entity by id. Returns OPENBOF_EDITOR_STATUS_NOT_FOUND if invalid. */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_destroy_entity(openbof_editor_host_t* host,
                                                                         uint64_t entity_id);

/** Load/warp to a scene described by a JSON scene spec object. */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_load_scene(openbof_editor_host_t* host,
                                                                     const char* scene_spec_json);

/**
 * Read a live runtime state domain as NUL-terminated JSON.
 * Supported domains: party, battle, inventory, scaling, atmosphere, flags,
 * dialogue, shop, encounters, camera, audio, locale.
 * Supports query-size semantics (NULL, 0). Returns NOT_FOUND for unknown domains.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_get_state_json(const openbof_editor_host_t* host,
                                                                         const char* domain, char* out_buf, size_t cap,
                                                                         size_t* out_written);

/**
 * Merge a JSON object patch into a live runtime state domain.
 * Returns NOT_FOUND for unknown domains and INVALID_ARGUMENT for invalid JSON.
 */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_set_state_json(openbof_editor_host_t* host,
                                                                         const char* domain, const char* patch_json);

/** Set simulation time scale multiplier (finite value in [0.0, 16.0], default 1.0). */
OPENBOF_EDITOR_API openbof_editor_status_t openbof_editor_set_time_scale(openbof_editor_host_t* host,
                                                                         double time_scale);

#ifdef __cplusplus
}
#endif

#endif /* OPENBOF_EDITOR_HOST_H */
